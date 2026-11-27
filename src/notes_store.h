#ifndef NOTES_STORE_H
#define NOTES_STORE_H

#include <stddef.h>
#include <stdint.h>

#define NOTE_TITLE_MAX 128
#define NOTE_PATH_MAX  512

typedef struct {
    uint64_t id;
    char title[NOTE_TITLE_MAX];
    char *body;
    size_t body_len;
    size_t body_cap;
    int64_t created_at;
    int64_t updated_at;
    int pinned;
} Note;

typedef struct {
    Note *items;
    size_t count;
    size_t capacity;
    uint64_t next_id;
    char base_dir[NOTE_PATH_MAX];
} NoteStore;

/* Initialize store and load existing notes from base_dir.
 * Seeds atmospheric Skyrim-themed starter entries if base_dir has no notes. */
int notes_store_init(NoteStore *store, const char *base_dir);

/* Free all memory owned by the store. */
void notes_store_free(NoteStore *store);

/* Create a new note, persist it to disk, and return pointer to the stored Note (or NULL). */
Note *notes_store_create(NoteStore *store, const char *title, const char *body);

/* Find a note by id. Returns NULL if not found. */
Note *notes_store_find(NoteStore *store, uint64_t id);

/* Update a note's title, body, and/or pinned state, and persist to disk. */
int notes_store_update(NoteStore *store, uint64_t id, const char *title, const char *body, int pinned);

/* Delete a note from memory and disk. Returns 0 on success, -1 if not found. */
int notes_store_delete(NoteStore *store, uint64_t id);

/* Sort notes: pinned first, then descending updated_at. */
void notes_store_sort(NoteStore *store);

#endif /* NOTES_STORE_H */
