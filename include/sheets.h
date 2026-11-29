#ifndef SHEETS_H
#define SHEETS_H

#include <stddef.h>

int sheets_read_cell(const char *cell, char *value, size_t size);
int sheets_update_cell(const char *cell,const char *value);

int sheets_append_cell(const char *cell, const char *new_text);


#endif
