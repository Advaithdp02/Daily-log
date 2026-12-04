#include <stdio.h>
#include <string.h>

#include "auth.h"
#include "config.h"
#include "sheets.h"
#include "time.h"

static void usage(const char *prog) {
  printf("Usage:\n");
  printf("  %s help               show this help\n", prog);
  printf("  %s do \"text\"          add a task\n", prog);
  printf("  %s did \"text\"         add completed work\n", prog);
  printf("  %s show               show both lists\n", prog);
  printf("  %s show -do           show only tasks\n", prog);
  printf("  %s show -did          show only completed work\n", prog);
}

static int print_cell(const char *label, const char *cell, const char *empty) {
  char value[4096];

  if (sheets_read_cell(cell, value, sizeof(value)) != 0) {
    fprintf(stderr, "Failed to read %s\n", label);
    return 1;
  }

  printf("%s:\n%s\n\n", label, value[0] ? value : empty);
  return 0;
}

int main(int argc, char *argv[]) {
  if (config_init() != 0 || config_load() != 0) {
    fprintf(stderr, "Failed to load configuration\n");
    return 1;
  }

  if (argc < 2) {
    usage(argv[0]);
    return 0;
  }

  if (strcmp(argv[1], "help") == 0) {
    usage(argv[0]);
    return 0;
  }

  if (auth_init() != 0) {
    fprintf(stderr, "Authentication failed\n");
    return 1;
  }

  int day, month, year;
  int number;
  int result = 0;
  FILE *file = fopen("date.txt", "r");
  if (file == NULL) {
    file = fopen("date.txt", "w");
    day = 1;
    month = 1;
    year = 1;
    fprintf(file, "1-1-1\n");
    printf("Enter the previous row number\n");
    if (fscanf(stdin, "%d", &number) != 1) {
      fclose(file);
      return 1;
    }
    fprintf(file, "%d", number);
    fclose(file);
  } else {
    if (fscanf(file, "%d-%d-%d", &day, &month, &year) != 3 ||
        fscanf(file, "%d", &number) != 1) {
      fprintf(stderr, "Invalid date.txt (expected date and row number)\n");
      fclose(file);
      return 1;
    }
    fclose(file);
  }

  time_t now = time(NULL);
  struct tm *today = localtime(&now);
  int current_day = today->tm_mday;
  int current_month = today->tm_mon + 1;
  int current_year = today->tm_year + 1900;
  if (current_day != day || current_month != month || current_year != year) {
    file = fopen("date.txt", "w");
    if (file == NULL) {
      fprintf(stderr, "File cannot be opened\n");
      return 1;
    }
    fprintf(file, "%d-%d-%d\n", current_day, current_month, current_year);
    fprintf(file, "%d", number + 1);
    fclose(file);
    char row[20];
    char date[20];
    snprintf(row, sizeof(row), "A%d", number+1);
    strftime(date, sizeof(date), "%d-%m-%Y", today);
    result = sheets_update_cell(row, date);
  }

  if (strcmp(argv[1], "do") == 0 || strcmp(argv[1], "did") == 0) {
    if (argc < 3) {
      fprintf(stderr, "Missing text\n");
      usage(argv[0]);
      return 1;
    }
    int is_did = strcmp(argv[1], "did") == 0;
    char row[20];
    snprintf(row, sizeof(row), "%s%d", is_did ? "B" : "C", number);
    result = sheets_append_cell(row, argv[2]);
  } else if (strcmp(argv[1], "show") == 0) {
    char did_cell[10];
    char do_cell[10];
    snprintf(did_cell, sizeof(did_cell), "B%d", number);
    snprintf(do_cell, sizeof(do_cell), "C%d", number);

    if (argc == 2) {
      result = print_cell("WHAT I DID", did_cell, "Nothing recorded");
      if (result == 0)
        result = print_cell("WHAT TO DO NEXT", do_cell, "No task set");
    } else if (argc == 3 && strcmp(argv[2], "-do") == 0) {
      result = print_cell("WHAT TO DO NEXT", do_cell, "No task set");
    } else if (argc == 3 && strcmp(argv[2], "-did") == 0) {
      result = print_cell("WHAT I DID", did_cell, "Nothing recorded");
    } else {
      usage(argv[0]);
      return 1;
    }
    return result == 0 ? 0 : 1;
  } else {
    usage(argv[0]);
    return 1;
  }

  if (result == 0)
    printf("Success!\n");
  else
    printf("Failed!\n");

  return result == 0 ? 0 : 1;
}
