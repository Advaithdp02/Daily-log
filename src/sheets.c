#include "sheets.h"
#include "auth.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <curl/curl.h>
#include <cjson/cJSON.h>

struct response_buffer
{
    char *data;
    size_t size;
    size_t capacity;
};

struct Response {
    char *data;
    size_t size;
};

static size_t write_callback(void *contents, size_t size,
                             size_t nmemb, void *userp)
{
    size_t total = size * nmemb;
    struct Response *response = userp;

    char *new_data = realloc(response->data, response->size + total + 1);

    if (new_data == NULL)
        return 0;

    response->data = new_data;

    memcpy(response->data + response->size, contents, total);
    response->size += total;
    response->data[response->size] = '\0';

    return total;
}

int sheets_read_cell(const char *cell, char *value, size_t size)
{
    if (!cell || !value || size == 0)
        return -1;

    value[0] = '\0';

    char token[2048];

    if (auth_get_access_token(token, sizeof(token)) != 0)
        return -1;

    const char *spreadsheet_id = config_get_spreadsheet_id();
    const char *sheet_name = config_get_sheet_name();

    char url[4096];

    snprintf(url, sizeof(url),
        "https://sheets.googleapis.com/v4/spreadsheets/%s/values/%s!%s",
        spreadsheet_id, sheet_name, cell);

    struct Response response = {
        .data = NULL,
        .size = 0
    };

    CURL *curl = curl_easy_init();

    if (!curl)
        return -1;

    struct curl_slist *headers = NULL;

    char auth_header[2200];

    snprintf(auth_header, sizeof(auth_header),
             "Authorization: Bearer %s", token);

    headers = curl_slist_append(headers, auth_header);
    headers = curl_slist_append(headers, "Content-Type: application/json");

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_callback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);

    CURLcode result = curl_easy_perform(curl);

    long http_status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_status);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (result != CURLE_OK || http_status != 200) {
        fprintf(stderr, "Google Sheets API error: %s\n",
                response.data ? response.data : curl_easy_strerror(result));

        free(response.data);
        return -1;
    }

    cJSON *json = cJSON_Parse(response.data);

    if (!json) {
        free(response.data);
        return -1;
    }

    cJSON *values = cJSON_GetObjectItem(json, "values");
    size_t used = 0;

    if (cJSON_IsArray(values)) {
        int row_count = cJSON_GetArraySize(values);

        for (int i = 0; i < row_count; i++) {
            cJSON *row = cJSON_GetArrayItem(values, i);

            if (!cJSON_IsArray(row))
                continue;

            cJSON *item = cJSON_GetArrayItem(row, 0);

            if (!cJSON_IsString(item) || !item->valuestring)
                continue;

            if (used > 0 && used + 1 < size)
                value[used++] = '\n';

            size_t remaining = size - 1 - used;
            size_t len = strlen(item->valuestring);

            if (len > remaining)
                len = remaining;

            memcpy(value + used, item->valuestring, len);
            used += len;
            value[used] = '\0';
        }
    }

    value[used] = '\0';

    cJSON_Delete(json);
    free(response.data);

    return 0;
}
static size_t write_response(void *contents, size_t size, size_t nmemb,
                             void *userdata)
{
    size_t chunk_size = size * nmemb;
    struct response_buffer *buffer = userdata;

    if (chunk_size > SIZE_MAX - buffer->size - 1)
    {
        return 0;
    }

    size_t needed = buffer->size + chunk_size + 1;

    if (needed > buffer->capacity)
    {
        size_t capacity = buffer->capacity == 0 ? 1024 : buffer->capacity;

        while (capacity < needed)
        {
            capacity *= 2;
        }

        char *data = realloc(buffer->data, capacity);

        if (data == NULL)
        {
            return 0;
        }

        buffer->data = data;
        buffer->capacity = capacity;
    }

    memcpy(buffer->data + buffer->size, contents, chunk_size);
    buffer->size += chunk_size;
    buffer->data[buffer->size] = '\0';

    return chunk_size;
}

int sheets_update_cell(const char *cell, const char *value)
{
    const char *spreadsheet_id = config_get_spreadsheet_id();
    const char *sheet_name = config_get_sheet_name();

    char range[256];
    snprintf(range, sizeof(range), "%s!%s", sheet_name, cell);

    char url[2048];
    snprintf(
        url,
        sizeof(url),
        "https://sheets.googleapis.com/v4/spreadsheets/%s/values/%s?valueInputOption=USER_ENTERED",
        spreadsheet_id,
        range
    );

    char token[4096];

    if (auth_get_access_token(token, sizeof(token)) != 0)
    {
        fprintf(stderr, "Failed to get access token\n");
        return -1;
    }

    cJSON *root = cJSON_CreateObject();
    cJSON *values = cJSON_CreateArray();
    cJSON *row = cJSON_CreateArray();

    cJSON_AddItemToArray(row, cJSON_CreateString(value));
    cJSON_AddItemToArray(values, row);
    cJSON_AddItemToObject(root, "values", values);

    char *json_body = cJSON_PrintUnformatted(root);

    CURL *curl = curl_easy_init();

    if (!curl)
    {
        fprintf(stderr, "Failed to initialize CURL\n");
        cJSON_Delete(root);
        free(json_body);
        return -1;
    }

    struct curl_slist *headers = NULL;

    char auth_header[4200];
    snprintf(auth_header, sizeof(auth_header), "Authorization: Bearer %s", token);

    headers = curl_slist_append(headers, auth_header);
    headers = curl_slist_append(headers, "Content-Type: application/json");

    struct response_buffer response = {0};

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_response);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);

    long status_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    cJSON_Delete(root);
    free(json_body);

    if (res != CURLE_OK)
    {
        fprintf(stderr, "CURL error: %s\n", curl_easy_strerror(res));
        free(response.data);
        return -1;
    }

    if (status_code < 200 || status_code >= 300)
    {
        fprintf(stderr, "Google API error: HTTP %ld\n", status_code);
        fprintf(stderr, "%s\n", response.data ? response.data : "");
        free(response.data);
        return -1;
    }

    printf("Cell %s updated successfully!\n", cell);

    free(response.data);
    return 0;
}
int sheets_append_cell(const char *cell, const char *new_text)
{
    char existing[4096];
    char combined[8192];

    if (sheets_read_cell(cell, existing, sizeof(existing)) != 0) {
        return -1;
    }

    if (strlen(existing) > 0) {
        snprintf(combined, sizeof(combined), "%s\n- %s",
                 existing, new_text);
    } else {
        snprintf(combined, sizeof(combined), "- %s", new_text);
    }

    if (sheets_update_cell(cell, combined) != 0) {
        return -1;
    }

    return 0;
}

