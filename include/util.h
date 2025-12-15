#ifndef UTIL_H
#define UTIL_H

#include <types.h>
#include <time.h>
#include <stdbool.h>

//varaiables globales
extern task_type tasks[];
extern size_t tasks_count;

bool is_number(const char *s);
int to_run_or_not_to_run(const task_type *task, const struct tm *current_time);
int load_all_tasks(void);
void cooldown(void);
int comparer_string (const void *string1, const void *string2);
int read_uint16_be(const char *path, uint16_t *out);
int read_uint32_be(const char *path, uint32_t *out);
void print_the_command(struct command2* cmd);

#endif