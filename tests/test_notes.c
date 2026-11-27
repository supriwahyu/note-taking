#define _POSIX_C_SOURCE 200809L
#include "notes_store.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void cleanup_dir(const char *dir) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", dir);
    int r = system(cmd);
    (void)r;
}

int main(void) {
    char tmp_dir[] = "/tmp/skyrim_notes_test_XXXXXX";
    char *dir = mkdtemp(tmp_dir);
    assert(dir != NULL);

    NoteStore store;
    assert(notes_store_init(&store, dir) == 0);
    /* Should seed 2 default Skyrim entries on fresh directory */
    assert(store.count == 2);
    assert(store.items[0].pinned == 1);

    Note *n = notes_store_create(&store, "Whiterun Supplies", "Buy sweetrolls and iron ingots.");
    assert(n != NULL);
    uint64_t created_id = n->id;
    assert(store.count == 3);

    assert(notes_store_update(&store, created_id, "Whiterun Provisions",
                              "Buy sweetrolls, iron ingots, and torches.", 1) == 0);
    Note *found = notes_store_find(&store, created_id);
    assert(found != NULL);
    assert(strcmp(found->title, "Whiterun Provisions") == 0);
    assert(found->pinned == 1);

    notes_store_free(&store);

    /* Reload from disk and verify persistence */
    assert(notes_store_init(&store, dir) == 0);
    assert(store.count == 3);
    found = notes_store_find(&store, created_id);
    assert(found != NULL);
    assert(strcmp(found->title, "Whiterun Provisions") == 0);
    assert(strstr(found->body, "torches") != NULL);
    assert(found->pinned == 1);

    /* Delete and verify removal */
    assert(notes_store_delete(&store, created_id) == 0);
    assert(store.count == 2);
    assert(notes_store_find(&store, created_id) == NULL);

    notes_store_free(&store);
    cleanup_dir(dir);

    printf("All notes_store tests passed!\n");
    return 0;
}
