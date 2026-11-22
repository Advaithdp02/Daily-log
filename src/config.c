#define _POSIX_C_SOURCE 200809L

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <cjson/cJSON.h>

static char config_dir[4096];
static char credentials_path[4096];
static char token_path[4096];
static char config_path[4096];

static char spreadsheet_id[512];
static char sheet_name[256];

/* -------------------------------------------------- */
/* Build paths                                        */
/* -------------------------------------------------- */

static int build_paths(void)
{
    if (getcwd(config_dir, sizeof(config_dir)) == NULL)
    {
        perror("getcwd");
        return -1;
    }

    if (snprintf(credentials_path, sizeof(credentials_path),
                 "%s/credentials.json", config_dir)
        >= (int)sizeof(credentials_path))
    {
        fprintf(stderr, "Error: credentials path is too long\n");
        return -1;
    }

    if (snprintf(token_path, sizeof(token_path),
                 "%s/token.json", config_dir)
        >= (int)sizeof(token_path))
    {
        fprintf(stderr, "Error: token path is too long\n");
        return -1;
    }

    if (snprintf(config_path, sizeof(config_path),
                 "%s/config.json", config_dir)
        >= (int)sizeof(config_path))
    {
        fprintf(stderr, "Error: config file path is too long\n");
        return -1;
    }

    return 0;
}

/* -------------------------------------------------- */
/* Initialize paths to the current working directory   */
/* -------------------------------------------------- */

int config_init(void)
{
    return build_paths();
}

/* -------------------------------------------------- */
/* Load config.json                                   */
/* -------------------------------------------------- */

int config_load(void)
{
    FILE *file = fopen(config_path, "r");

    if (file == NULL)
    {
        fprintf(stderr, "Unable to open config file: %s\n",
                config_path);
        return -1;
    }

    char buffer[8192];

    size_t bytes_read = fread(buffer, 1, sizeof(buffer) - 1, file);

    buffer[bytes_read] = '\0';

    fclose(file);

    cJSON *json = cJSON_Parse(buffer);

    if (json == NULL)
    {
        fprintf(stderr, "Invalid config.json\n");
        return -1;
    }

    cJSON *spreadsheet =
        cJSON_GetObjectItemCaseSensitive(json, "spreadsheet_id");

    cJSON *sheet =
        cJSON_GetObjectItemCaseSensitive(json, "sheet_name");

    if (cJSON_IsString(spreadsheet) &&
        spreadsheet->valuestring != NULL)
    {
        snprintf(spreadsheet_id, sizeof(spreadsheet_id),
                 "%s", spreadsheet->valuestring);
    }

    if (cJSON_IsString(sheet) &&
        sheet->valuestring != NULL)
    {
        snprintf(sheet_name, sizeof(sheet_name),
                 "%s", sheet->valuestring);
    }

    cJSON_Delete(json);

    return 0;
}

/* -------------------------------------------------- */
/* Getters                                            */
/* -------------------------------------------------- */

const char *config_get_spreadsheet_id(void)
{
    return spreadsheet_id;
}

const char *config_get_sheet_name(void)
{
    return sheet_name;
}

const char *config_get_config_dir(void)
{
    return config_dir;
}

const char *config_get_credentials_path(void)
{
    return credentials_path;
}

const char *config_get_token_path(void)
{
    return token_path;
}

const char *config_get_config_path(void)
{
    return config_path;
}
