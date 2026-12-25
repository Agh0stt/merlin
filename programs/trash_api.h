#ifndef MERLIN_TRASH_API_H
#define MERLIN_TRASH_API_H

#include "merlin.h"

#define MERLIN_TRASH_CAPACITY 64

typedef struct merlin_trash_entry {
    char id[10];
    char original_path[32];
    unsigned int days_since_epoch;
    unsigned int seconds_today;
} merlin_trash_entry;

int merlin_trash_move(const char *path);
int merlin_trash_list(merlin_trash_entry *entries, unsigned int capacity);
int merlin_trash_restore(const char *id);
int merlin_trash_delete(const char *id);
int merlin_trash_empty(void);
int merlin_trash_reap(void);

#endif
