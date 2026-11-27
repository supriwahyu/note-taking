#define _POSIX_C_SOURCE 200809L
#include "notes_store.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static int ensure_dir_exists(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) {
        return S_ISDIR(st.st_mode) ? 0 : -1;
    }
    char tmp[NOTE_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    size_t len = strlen(tmp);
    if (len == 0) return -1;
    if (tmp[len - 1] == '/') tmp[len - 1] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
    return 0;
}

static void note_set_body(Note *note, const char *body) {
    if (!body) body = "";
    size_t len = strlen(body);
    size_t needed = len + 1;
    if (needed < 256) needed = 256;
    if (needed > note->body_cap) {
        char *nb = (char *)realloc(note->body, needed);
        if (!nb) return;
        note->body = nb;
        note->body_cap = needed;
    }
    memcpy(note->body, body, len + 1);
    note->body_len = len;
}

static void note_set_title(Note *note, const char *title) {
    if (!title) title = "";
    size_t i = 0;
    while (title[i] && i < NOTE_TITLE_MAX - 1) {
        char c = title[i];
        note->title[i] = (c == '\n' || c == '\r') ? ' ' : c;
        i++;
    }
    note->title[i] = '\0';
}

static int note_write_disk(const NoteStore *store, const Note *note) {
    char path[NOTE_PATH_MAX + 64];
    char tmp_path[NOTE_PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/note_%llu.txt",
             store->base_dir, (unsigned long long)note->id);
    snprintf(tmp_path, sizeof(tmp_path), "%s/note_%llu.tmp",
             store->base_dir, (unsigned long long)note->id);

    FILE *f = fopen(tmp_path, "wb");
    if (!f) return -1;

    fprintf(f, "SKYRIM_NOTE_V1\n");
    fprintf(f, "id:%llu\n", (unsigned long long)note->id);
    fprintf(f, "created:%lld\n", (long long)note->created_at);
    fprintf(f, "updated:%lld\n", (long long)note->updated_at);
    fprintf(f, "pinned:%d\n", note->pinned ? 1 : 0);
    fprintf(f, "title:%s\n", note->title);
    fprintf(f, "---\n");
    if (note->body && note->body_len > 0) {
        fwrite(note->body, 1, note->body_len, f);
    }
    fflush(f);
    fclose(f);

    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return -1;
    }
    return 0;
}

static int note_read_disk(const char *path, Note *out) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;

    memset(out, 0, sizeof(*out));
    char line[1024];
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return -1;
    }
    if (strncmp(line, "SKYRIM_NOTE_V1", 14) != 0) {
        fclose(f);
        return -1;
    }

    int found_sep = 0;
    while (fgets(line, sizeof(line), f)) {
        size_t l = strlen(line);
        while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r')) {
            line[--l] = '\0';
        }
        if (strcmp(line, "---") == 0) {
            found_sep = 1;
            break;
        }
        if (strncmp(line, "id:", 3) == 0) {
            out->id = strtoull(line + 3, NULL, 10);
        } else if (strncmp(line, "created:", 8) == 0) {
            out->created_at = strtoll(line + 8, NULL, 10);
        } else if (strncmp(line, "updated:", 8) == 0) {
            out->updated_at = strtoll(line + 8, NULL, 10);
        } else if (strncmp(line, "pinned:", 7) == 0) {
            out->pinned = atoi(line + 7) != 0;
        } else if (strncmp(line, "title:", 6) == 0) {
            note_set_title(out, line + 6);
        }
    }

    if (!found_sep || out->id == 0) {
        fclose(f);
        return -1;
    }

    long cur = ftell(f);
    fseek(f, 0, SEEK_END);
    long end = ftell(f);
    fseek(f, cur, SEEK_SET);

    size_t body_size = (end > cur) ? (size_t)(end - cur) : 0;
    size_t cap = body_size + 1;
    if (cap < 256) cap = 256;
    out->body = (char *)malloc(cap);
    if (!out->body) {
        fclose(f);
        return -1;
    }
    out->body_cap = cap;
    if (body_size > 0) {
        size_t n = fread(out->body, 1, body_size, f);
        out->body[n] = '\0';
        out->body_len = n;
    } else {
        out->body[0] = '\0';
        out->body_len = 0;
    }
    fclose(f);
    return 0;
}

static int compare_notes(const void *a, const void *b) {
    const Note *na = (const Note *)a;
    const Note *nb = (const Note *)b;
    if (na->pinned != nb->pinned) {
        return nb->pinned - na->pinned;
    }
    if (nb->updated_at > na->updated_at) return 1;
    if (nb->updated_at < na->updated_at) return -1;
    if (nb->id > na->id) return 1;
    if (nb->id < na->id) return -1;
    return 0;
}

void notes_store_sort(NoteStore *store) {
    if (store->count > 1) {
        qsort(store->items, store->count, sizeof(Note), compare_notes);
    }
}

static Note *store_append_note(NoteStore *store, const Note *n) {
    if (store->count >= store->capacity) {
        size_t new_cap = store->capacity == 0 ? 16 : store->capacity * 2;
        Note *arr = (Note *)realloc(store->items, new_cap * sizeof(Note));
        if (!arr) return NULL;
        store->items = arr;
        store->capacity = new_cap;
    }
    store->items[store->count] = *n;
    return &store->items[store->count++];
}

static void seed_default_notes(NoteStore *store) {
    Note *n1 = notes_store_create(
        store,
        "Bleak Falls Barrow",
        "17th of Last Seed\n\n"
        "Farengar seeks the Dragonstone from the Nordic ruins above Riverwood.\n"
        "Locals speak of bandits camping near the outer watchtower and ancient\n"
        "draugr stirring in the sanctum below.\n\n"
        "- Bring torches and frostbite antidote\n"
        "- Watch the swinging blade traps past the golden claw door"
    );
    if (n1) {
        notes_store_update(store, n1->id, n1->title, n1->body, 1);
    }

    notes_store_create(
        store,
        "Alchemy & Tonics",
        "Common mixtures for the road:\n\n"
        "Restore Health:\n"
        "  Wheat + Blue Mountain Flower\n\n"
        "Fortify Smithing:\n"
        "  Blisterwort + Glowing Mushroom\n\n"
        "Resist Frost:\n"
        "  Snowberries + Thistle Branch"
    );
}

int notes_store_init(NoteStore *store, const char *base_dir) {
    memset(store, 0, sizeof(*store));
    if (!base_dir || !base_dir[0]) {
        base_dir = "./notes_data";
    }
    snprintf(store->base_dir, sizeof(store->base_dir), "%s", base_dir);

    if (ensure_dir_exists(store->base_dir) != 0) {
        return -1;
    }

    store->next_id = 1;

    DIR *dir = opendir(store->base_dir);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (strncmp(ent->d_name, "note_", 5) != 0) continue;
            size_t len = strlen(ent->d_name);
            if (len < 10 || strcmp(ent->d_name + len - 4, ".txt") != 0) continue;

            char path[NOTE_PATH_MAX + 260];
            snprintf(path, sizeof(path), "%s/%s", store->base_dir, ent->d_name);

            Note loaded;
            if (note_read_disk(path, &loaded) == 0) {
                if (loaded.id >= store->next_id) {
                    store->next_id = loaded.id + 1;
                }
                if (!store_append_note(store, &loaded)) {
                    free(loaded.body);
                }
            }
        }
        closedir(dir);
    }

    if (store->count == 0) {
        seed_default_notes(store);
    } else {
        notes_store_sort(store);
    }
    return 0;
}

void notes_store_free(NoteStore *store) {
    for (size_t i = 0; i < store->count; i++) {
        free(store->items[i].body);
    }
    free(store->items);
    memset(store, 0, sizeof(*store));
}

Note *notes_store_create(NoteStore *store, const char *title, const char *body) {
    Note n;
    memset(&n, 0, sizeof(n));
    n.id = store->next_id++;
    int64_t now = (int64_t)time(NULL);
    n.created_at = now;
    n.updated_at = now;
    n.pinned = 0;
    note_set_title(&n, (title && title[0]) ? title : "Untitled Entry");
    note_set_body(&n, body ? body : "");

    if (note_write_disk(store, &n) != 0) {
        free(n.body);
        return NULL;
    }
    Note *stored = store_append_note(store, &n);
    if (!stored) {
        free(n.body);
        return NULL;
    }
    uint64_t created_id = stored->id;
    notes_store_sort(store);
    return notes_store_find(store, created_id);
}

Note *notes_store_find(NoteStore *store, uint64_t id) {
    for (size_t i = 0; i < store->count; i++) {
        if (store->items[i].id == id) {
            return &store->items[i];
        }
    }
    return NULL;
}

int notes_store_update(NoteStore *store, uint64_t id, const char *title, const char *body, int pinned) {
    Note *n = notes_store_find(store, id);
    if (!n) return -1;

    if (title) note_set_title(n, title);
    if (body) note_set_body(n, body);
    n->pinned = pinned ? 1 : 0;
    n->updated_at = (int64_t)time(NULL);

    int res = note_write_disk(store, n);
    notes_store_sort(store);
    return res;
}

int notes_store_delete(NoteStore *store, uint64_t id) {
    size_t idx = store->count;
    for (size_t i = 0; i < store->count; i++) {
        if (store->items[i].id == id) {
            idx = i;
            break;
        }
    }
    if (idx == store->count) return -1;

    char path[NOTE_PATH_MAX + 64];
    snprintf(path, sizeof(path), "%s/note_%llu.txt",
             store->base_dir, (unsigned long long)id);
    remove(path);

    free(store->items[idx].body);
    if (idx + 1 < store->count) {
        memmove(&store->items[idx], &store->items[idx + 1],
                (store->count - idx - 1) * sizeof(Note));
    }
    store->count--;
    return 0;
}
