#define _POSIX_C_SOURCE 200809L

#include "auth.h"
#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <openssl/sha.h>

#include <curl/curl.h>
#include <cjson/cJSON.h>

/* -------------------------------------------------- */
/* OAuth data                                         */
/* -------------------------------------------------- */

#define TOKEN_BUFFER_SIZE 8192
#define RESPONSE_BUFFER_SIZE 16384
#define AUTH_URL_SIZE 8192

#define GOOGLE_AUTH_URL "https://accounts.google.com/o/oauth2/v2/auth"
#define GOOGLE_TOKEN_URL "https://oauth2.googleapis.com/token"
#define OAUTH_SCOPE "https://www.googleapis.com/auth/spreadsheets"

/* Register http://127.0.0.1:9004 as an authorized redirect URI in
 * your Google Cloud OAuth client. Override with DAILYLOG_OAUTH_PORT. */
#define OAUTH_REDIRECT_PORT 9004
#define OAUTH_TIMEOUT_SECONDS 300

static char client_id[2048];
static char client_secret[2048];

static char access_token[TOKEN_BUFFER_SIZE];
static char refresh_token[TOKEN_BUFFER_SIZE];

static time_t expires_at = 0;

static int save_token(void);

/* -------------------------------------------------- */
/* HTTP response buffer                               */
/* -------------------------------------------------- */

struct response_buffer
{
    char data[RESPONSE_BUFFER_SIZE];
    size_t size;
};

/* -------------------------------------------------- */
/* CURL callback                                      */
/* -------------------------------------------------- */

static size_t response_write_callback(
    void *contents,
    size_t size,
    size_t nmemb,
    void *user_data)
{
    size_t total_size = size * nmemb;

    struct response_buffer *response =
        (struct response_buffer *)user_data;

    if (response->size + total_size >= RESPONSE_BUFFER_SIZE)
    {
        return 0;
    }

    memcpy(
        response->data + response->size,
        contents,
        total_size
    );

    response->size += total_size;

    response->data[response->size] = '\0';

    return total_size;
}

/* -------------------------------------------------- */
/* Read JSON file                                     */
/* -------------------------------------------------- */

static cJSON *read_json_file(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file == NULL)
    {
        return NULL;
    }

    char buffer[16384];

    size_t bytes_read =
        fread(buffer, 1, sizeof(buffer) - 1, file);

    buffer[bytes_read] = '\0';

    fclose(file);

    return cJSON_Parse(buffer);
}

/* -------------------------------------------------- */
/* Save JSON file securely                            */
/* -------------------------------------------------- */

static int save_json_file(const char *path, cJSON *json)
{
    char *json_string = cJSON_Print(json);

    if (json_string == NULL)
    {
        return -1;
    }

    FILE *file = fopen(path, "w");

    if (file == NULL)
    {
        perror("fopen");
        cJSON_free(json_string);
        return -1;
    }

    /* Restrict file permissions */
    chmod(path, 0600);

    fprintf(file, "%s\n", json_string);

    fclose(file);

    cJSON_free(json_string);

    return 0;
}

/* -------------------------------------------------- */
/* OAuth helper functions                             */
/* -------------------------------------------------- */

static const char base64url_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789-_";

static void base64url_encode(
    const unsigned char *data,
    size_t length,
    char *output)
{
    size_t i = 0;
    size_t o = 0;

    while (i + 2 < length)
    {
        unsigned int value =
            ((unsigned int)data[i] << 16) |
            ((unsigned int)data[i + 1] << 8) |
            (unsigned int)data[i + 2];

        output[o++] = base64url_alphabet[(value >> 18) & 0x3f];
        output[o++] = base64url_alphabet[(value >> 12) & 0x3f];
        output[o++] = base64url_alphabet[(value >> 6) & 0x3f];
        output[o++] = base64url_alphabet[value & 0x3f];

        i += 3;
    }

    if (i < length)
    {
        unsigned int value =
            (unsigned int)data[i] << 16;

        if (i + 1 < length)
        {
            value |= (unsigned int)data[i + 1] << 8;
        }

        output[o++] = base64url_alphabet[(value >> 18) & 0x3f];
        output[o++] = base64url_alphabet[(value >> 12) & 0x3f];

        if (i + 1 < length)
        {
            output[o++] = base64url_alphabet[(value >> 6) & 0x3f];
        }
    }

    output[o] = '\0';
}

static int random_bytes(unsigned char *buffer, size_t length)
{
    FILE *file = fopen("/dev/urandom", "rb");

    if (file == NULL)
    {
        return -1;
    }

    size_t read_bytes = fread(buffer, 1, length, file);

    fclose(file);

    return read_bytes == length ? 0 : -1;
}

static int oauth_port(void)
{
    const char *value = getenv("DAILYLOG_OAUTH_PORT");

    if (value == NULL || *value == '\0')
    {
        return OAUTH_REDIRECT_PORT;
    }

    char *end = NULL;
    long port = strtol(value, &end, 10);

    if (end == value || *end != '\0' || port < 1 || port > 65535)
    {
        fprintf(stderr,
                "Invalid DAILYLOG_OAUTH_PORT: %s\n",
                value);
        return -1;
    }

    return (int)port;
}

static void oauth_redirect_uri(
    char *buffer,
    size_t size,
    int port)
{
    snprintf(buffer, size, "http://127.0.0.1:%d", port);
}

static void open_browser(const char *url)
{
    pid_t child = fork();

    if (child != 0)
    {
        return;
    }

#ifdef __APPLE__
    execlp("open", "open", url, (char *)NULL);
#else
    execlp("xdg-open", "xdg-open", url, (char *)NULL);
#endif

    _exit(127);
}

static char *url_escape(CURL *curl, const char *value)
{
    return curl_easy_escape(curl, value, 0);
}

static int parse_query_value(
    const char *request,
    const char *name,
    char *output,
    size_t output_size,
    CURL *curl)
{
    const char *start = strstr(request, name);

    if (start == NULL)
    {
        return -1;
    }

    start += strlen(name);

    char raw[4096];
    size_t length = 0;

    while (*start != '\0' &&
           *start != '&' &&
           *start != ' ' &&
           *start != '\r' &&
           *start != '\n')
    {
        if (length + 1 >= sizeof(raw))
        {
            return -1;
        }

        raw[length++] = *start++;
    }

    raw[length] = '\0';

    int decoded_length = 0;

    char *decoded = curl_easy_unescape(
        curl,
        raw,
        (int)length,
        &decoded_length
    );

    if (decoded == NULL)
    {
        return -1;
    }

    if ((size_t)decoded_length >= output_size)
    {
        curl_free(decoded);
        return -1;
    }

    memcpy(output, decoded, (size_t)decoded_length);
    output[decoded_length] = '\0';

    curl_free(decoded);

    return 0;
}

static int wait_for_auth_code(
    const char *auth_url,
    const char *expected_state,
    char *code,
    size_t code_size)
{
    int port = oauth_port();

    if (port < 0)
    {
        return -1;
    }

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);

    if (server_fd < 0)
    {
        perror("socket");
        return -1;
    }

    int reuse = 1;

    setsockopt(
        server_fd,
        SOL_SOCKET,
        SO_REUSEADDR,
        &reuse,
        sizeof(reuse)
    );

    struct sockaddr_in address;

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons((unsigned short)port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(
            server_fd,
            (struct sockaddr *)&address,
            sizeof(address)) != 0)
    {
        fprintf(stderr,
                "Error: cannot listen on 127.0.0.1:%d. "
                "Is another process using this port?\n",
                port);

        close(server_fd);
        return -1;
    }

    if (listen(server_fd, 1) != 0)
    {
        perror("listen");
        close(server_fd);
        return -1;
    }

    printf("\nOpening your browser for Google sign-in...\n");
    printf("If it does not open, visit this URL:\n%s\n\n", auth_url);

    open_browser(auth_url);

    fd_set read_fds;
    struct timeval timeout;

    FD_ZERO(&read_fds);
    FD_SET(server_fd, &read_fds);
    timeout.tv_sec = OAUTH_TIMEOUT_SECONDS;
    timeout.tv_usec = 0;

    int ready = select(
        server_fd + 1,
        &read_fds,
        NULL,
        NULL,
        &timeout
    );

    if (ready < 0)
    {
        perror("select");
        close(server_fd);
        return -1;
    }

    if (ready == 0)
    {
        fprintf(stderr,
                "Timed out waiting for browser authorization\n");
        close(server_fd);
        return -1;
    }

    int client_fd = accept(server_fd, NULL, NULL);

    close(server_fd);

    if (client_fd < 0)
    {
        perror("accept");
        return -1;
    }

    char request[8192];

    ssize_t received = recv(client_fd, request, sizeof(request) - 1, 0);

    if (received < 0)
    {
        perror("recv");
        close(client_fd);
        return -1;
    }

    request[received < 0 ? 0 : received] = '\0';

    static const char page[] =
        "<html><body><h1>Authentication complete</h1>"
        "<p>You can close this window and return to dailylog.</p>"
        "</body></html>";

    char response[1024];

    snprintf(
        response,
        sizeof(response),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html\r\n"
        "Content-Length: %zu\r\n"
        "Connection: close\r\n"
        "\r\n"
        "%s",
        sizeof(page) - 1,
        page
    );

    send(client_fd, response, strlen(response), 0);
    close(client_fd);

    CURL *curl = curl_easy_init();

    if (curl == NULL)
    {
        return -1;
    }

    char error[512];

    if (parse_query_value(
            request, "error=", error, sizeof(error), curl) == 0)
    {
        fprintf(stderr,
                "Google authorization failed: %s\n",
                error);
        curl_easy_cleanup(curl);
        return -1;
    }

    char state[512];
    char code_value[4096];

    if (parse_query_value(
            request, "state=", state, sizeof(state), curl) != 0 ||
        parse_query_value(
            request, "code=", code_value,
            sizeof(code_value), curl) != 0)
    {
        fprintf(stderr,
                "Authorization response did not contain a code\n");
        curl_easy_cleanup(curl);
        return -1;
    }

    curl_easy_cleanup(curl);

    if (strcmp(state, expected_state) != 0)
    {
        fprintf(stderr,
                "Authorization state mismatch; rejecting response\n");
        return -1;
    }

    snprintf(code, code_size, "%s", code_value);

    return 0;
}

static int exchange_code_for_token(
    CURL *curl,
    const char *code,
    const char *code_verifier,
    const char *redirect_uri)
{
    char *escaped_id = url_escape(curl, client_id);
    char *escaped_secret = url_escape(curl, client_secret);
    char *escaped_code = url_escape(curl, code);
    char *escaped_verifier = url_escape(curl, code_verifier);
    char *escaped_redirect = url_escape(curl, redirect_uri);

    if (!escaped_id || !escaped_secret || !escaped_code ||
        !escaped_verifier || !escaped_redirect)
    {
        curl_free(escaped_id);
        curl_free(escaped_secret);
        curl_free(escaped_code);
        curl_free(escaped_verifier);
        curl_free(escaped_redirect);
        return -1;
    }

    char post_data[16384];

    snprintf(
        post_data,
        sizeof(post_data),
        "client_id=%s"
        "&client_secret=%s"
        "&code=%s"
        "&code_verifier=%s"
        "&redirect_uri=%s"
        "&grant_type=authorization_code",
        escaped_id,
        escaped_secret,
        escaped_code,
        escaped_verifier,
        escaped_redirect
    );

    curl_free(escaped_id);
    curl_free(escaped_secret);
    curl_free(escaped_code);
    curl_free(escaped_verifier);
    curl_free(escaped_redirect);

    struct response_buffer response = {0};

    curl_easy_setopt(curl, CURLOPT_URL, GOOGLE_TOKEN_URL);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_data);
    curl_easy_setopt(
        curl,
        CURLOPT_WRITEFUNCTION,
        response_write_callback
    );
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode result = curl_easy_perform(curl);

    long http_status = 0;

    curl_easy_getinfo(
        curl,
        CURLINFO_RESPONSE_CODE,
        &http_status
    );

    if (result != CURLE_OK)
    {
        fprintf(stderr,
                "CURL error: %s\n",
                curl_easy_strerror(result));
        return -1;
    }

    if (http_status != 200)
    {
        fprintf(stderr,
                "Google OAuth error (HTTP %ld)\n",
                http_status);
        fprintf(stderr, "%s\n", response.data);
        return -1;
    }

    cJSON *json = cJSON_Parse(response.data);

    if (json == NULL)
    {
        fprintf(stderr, "Invalid OAuth response\n");
        return -1;
    }

    cJSON *access =
        cJSON_GetObjectItemCaseSensitive(json, "access_token");
    cJSON *refresh =
        cJSON_GetObjectItemCaseSensitive(json, "refresh_token");
    cJSON *expires_in =
        cJSON_GetObjectItemCaseSensitive(json, "expires_in");

    if (!cJSON_IsString(access) ||
        !cJSON_IsString(refresh) ||
        !cJSON_IsNumber(expires_in))
    {
        fprintf(stderr,
                "OAuth response missing required tokens\n");
        cJSON_Delete(json);
        return -1;
    }

    snprintf(
        access_token,
        sizeof(access_token),
        "%s",
        access->valuestring
    );

    snprintf(
        refresh_token,
        sizeof(refresh_token),
        "%s",
        refresh->valuestring
    );

    expires_at =
        time(NULL) + (time_t)expires_in->valuedouble;

    cJSON_Delete(json);

    if (save_token() != 0)
    {
        fprintf(stderr, "Failed to save token\n");
        return -1;
    }

    printf("Authorization complete. Token saved automatically.\n");

    return 0;
}

static int oauth_authorize(void)
{
    CURL *curl = curl_easy_init();

    if (curl == NULL)
    {
        fprintf(stderr, "Failed to initialize CURL\n");
        return -1;
    }

    unsigned char random[32];
    char code_verifier[128];
    char sha[32];
    char code_challenge[128];

    if (random_bytes(random, sizeof(random)) != 0)
    {
        curl_easy_cleanup(curl);
        return -1;
    }

    base64url_encode(random, sizeof(random), code_verifier);

    SHA256(
        (const unsigned char *)code_verifier,
        strlen(code_verifier),
        (unsigned char *)sha
    );

    base64url_encode((unsigned char *)sha, sizeof(sha), code_challenge);

    if (random_bytes(random, sizeof(random)) != 0)
    {
        curl_easy_cleanup(curl);
        return -1;
    }

    char state[128];

    base64url_encode(random, sizeof(random), state);

    int port = oauth_port();

    if (port < 0)
    {
        curl_easy_cleanup(curl);
        return -1;
    }

    char redirect_uri[256];

    oauth_redirect_uri(redirect_uri, sizeof(redirect_uri), port);

    char *escaped_id = url_escape(curl, client_id);
    char *escaped_redirect = url_escape(curl, redirect_uri);
    char *escaped_scope = url_escape(curl, OAUTH_SCOPE);
    char *escaped_challenge = url_escape(curl, code_challenge);
    char *escaped_state = url_escape(curl, state);

    if (!escaped_id || !escaped_redirect || !escaped_scope ||
        !escaped_challenge || !escaped_state)
    {
        curl_free(escaped_id);
        curl_free(escaped_redirect);
        curl_free(escaped_scope);
        curl_free(escaped_challenge);
        curl_free(escaped_state);
        curl_easy_cleanup(curl);
        return -1;
    }

    char auth_url[AUTH_URL_SIZE];

    snprintf(
        auth_url,
        sizeof(auth_url),
        "%s?"
        "client_id=%s"
        "&redirect_uri=%s"
        "&response_type=code"
        "&scope=%s"
        "&code_challenge=%s"
        "&code_challenge_method=S256"
        "&state=%s"
        "&access_type=offline"
        "&prompt=consent",
        GOOGLE_AUTH_URL,
        escaped_id,
        escaped_redirect,
        escaped_scope,
        escaped_challenge,
        escaped_state
    );

    curl_free(escaped_id);
    curl_free(escaped_redirect);
    curl_free(escaped_scope);
    curl_free(escaped_challenge);
    curl_free(escaped_state);

    printf(
        "Starting Google authorization...\n"
        "Note: register %s as an authorized redirect URI "
        "in your Google Cloud OAuth client.\n",
        redirect_uri
    );

    char code[4096];

    if (wait_for_auth_code(
            auth_url, state, code, sizeof(code)) != 0)
    {
        curl_easy_cleanup(curl);
        return -1;
    }

    int result = exchange_code_for_token(
        curl, code, code_verifier, redirect_uri
    );

    curl_easy_cleanup(curl);

    return result;
}

/* -------------------------------------------------- */
/* Load OAuth credentials                             */
/* -------------------------------------------------- */

static int load_credentials(void)
{
    cJSON *json =
        read_json_file(config_get_credentials_path());

    if (json == NULL)
    {
        fprintf(stderr,
                "Unable to read credentials.json\n");

        return -1;
    }

    cJSON *id =
        cJSON_GetObjectItemCaseSensitive(json, "client_id");

    cJSON *secret =
        cJSON_GetObjectItemCaseSensitive(json, "client_secret");

    if (!cJSON_IsString(id) ||
        !cJSON_IsString(secret))
    {
        fprintf(stderr,
                "Invalid credentials.json format\n");

        cJSON_Delete(json);

        return -1;
    }

    snprintf(client_id, sizeof(client_id),
             "%s", id->valuestring);

    snprintf(client_secret, sizeof(client_secret),
             "%s", secret->valuestring);

    cJSON_Delete(json);

    return 0;
}

/* -------------------------------------------------- */
/* Load token                                         */
/* -------------------------------------------------- */

static int load_token(void)
{
    cJSON *json =
        read_json_file(config_get_token_path());

    if (json == NULL)
    {
        /* Missing or unreadable token.json is handled by authorizing. */
        return -1;
    }

    cJSON *access =
        cJSON_GetObjectItemCaseSensitive(json, "access_token");

    cJSON *refresh =
        cJSON_GetObjectItemCaseSensitive(json, "refresh_token");

    cJSON *expiry =
        cJSON_GetObjectItemCaseSensitive(json, "expires_at");

    if (!cJSON_IsString(access) ||
        !cJSON_IsString(refresh) ||
        !cJSON_IsNumber(expiry))
    {
        fprintf(stderr,
                "Invalid token.json format\n");

        cJSON_Delete(json);

        return -1;
    }

    snprintf(access_token, sizeof(access_token),
             "%s", access->valuestring);

    snprintf(refresh_token, sizeof(refresh_token),
             "%s", refresh->valuestring);

    expires_at = (time_t)expiry->valuedouble;

    cJSON_Delete(json);

    return 0;
}

/* -------------------------------------------------- */
/* Save token                                         */
/* -------------------------------------------------- */

static int save_token(void)
{
    cJSON *json = cJSON_CreateObject();

    if (json == NULL)
    {
        return -1;
    }

    cJSON_AddStringToObject(
        json,
        "access_token",
        access_token
    );

    cJSON_AddStringToObject(
        json,
        "refresh_token",
        refresh_token
    );

    cJSON_AddNumberToObject(
        json,
        "expires_at",
        (double)expires_at
    );

    int result =
        save_json_file(config_get_token_path(), json);

    cJSON_Delete(json);

    return result;
}

/* -------------------------------------------------- */
/* Check credentials                                  */
/* -------------------------------------------------- */

int auth_credentials_exist(void)
{
    struct stat st;

    if (stat(config_get_credentials_path(), &st) != 0)
    {
        return 0;
    }

    if (stat(config_get_token_path(), &st) != 0)
    {
        return 0;
    }

    return 1;
}

/* -------------------------------------------------- */
/* Refresh access token                               */
/* -------------------------------------------------- */

int auth_refresh_token(void)
{
    if (strlen(refresh_token) == 0)
    {
        fprintf(stderr,
                "Refresh token is missing\n");

        return -1;
    }

    CURL *curl = curl_easy_init();

    if (curl == NULL)
    {
        fprintf(stderr,
                "Failed to initialize CURL\n");

        return -1;
    }

    char *escaped_client_id =
        curl_easy_escape(curl, client_id, 0);

    char *escaped_client_secret =
        curl_easy_escape(curl, client_secret, 0);

    char *escaped_refresh_token =
        curl_easy_escape(curl, refresh_token, 0);

    if (!escaped_client_id ||
        !escaped_client_secret ||
        !escaped_refresh_token)
    {
        curl_easy_cleanup(curl);

        return -1;
    }

    char post_data[8192];

    snprintf(
        post_data,
        sizeof(post_data),

        "client_id=%s"
        "&client_secret=%s"
        "&refresh_token=%s"
        "&grant_type=refresh_token",

        escaped_client_id,
        escaped_client_secret,
        escaped_refresh_token
    );

    struct response_buffer response = {0};

    curl_easy_setopt(
        curl,
        CURLOPT_URL,
        GOOGLE_TOKEN_URL
    );

    curl_easy_setopt(
        curl,
        CURLOPT_POST,
        1L
    );

    curl_easy_setopt(
        curl,
        CURLOPT_POSTFIELDS,
        post_data
    );

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEFUNCTION,
        response_write_callback
    );

    curl_easy_setopt(
        curl,
        CURLOPT_WRITEDATA,
        &response
    );

    curl_easy_setopt(
        curl,
        CURLOPT_TIMEOUT,
        30L
    );

    CURLcode result =
        curl_easy_perform(curl);

    long http_status = 0;

    curl_easy_getinfo(
        curl,
        CURLINFO_RESPONSE_CODE,
        &http_status
    );

    curl_free(escaped_client_id);
    curl_free(escaped_client_secret);
    curl_free(escaped_refresh_token);

    curl_easy_cleanup(curl);

    if (result != CURLE_OK)
    {
        fprintf(stderr,
                "CURL error: %s\n",
                curl_easy_strerror(result));

        return -1;
    }

    if (http_status != 200)
    {
        fprintf(stderr,
                "Google OAuth error (HTTP %ld)\n",
                http_status);

        fprintf(stderr,
                "%s\n",
                response.data);

        return -1;
    }

    /* Parse response */
    cJSON *json =
        cJSON_Parse(response.data);

    if (json == NULL)
    {
        fprintf(stderr,
                "Invalid OAuth response\n");

        return -1;
    }

    cJSON *new_access_token =
        cJSON_GetObjectItemCaseSensitive(
            json,
            "access_token"
        );

    cJSON *expires_in =
        cJSON_GetObjectItemCaseSensitive(
            json,
            "expires_in"
        );

    if (!cJSON_IsString(new_access_token) ||
        !cJSON_IsNumber(expires_in))
    {
        fprintf(stderr,
                "OAuth response missing required fields\n");

        cJSON_Delete(json);

        return -1;
    }

    snprintf(
        access_token,
        sizeof(access_token),
        "%s",
        new_access_token->valuestring
    );

    expires_at =
        time(NULL) + (time_t)expires_in->valuedouble;

    /*
     * Google normally does not return a new refresh token
     * during a refresh operation.
     * Preserve the existing one.
     */

    cJSON_Delete(json);

    if (save_token() != 0)
    {
        fprintf(stderr,
                "Failed to save token\n");

        return -1;
    }

    printf("Access token refreshed successfully\n");

    return 0;
}

/* -------------------------------------------------- */
/* Initialize authentication                           */
/* -------------------------------------------------- */

int auth_init(void)
{
    if (config_init() != 0)
    {
        return -1;
    }

    if (load_credentials() != 0)
    {
        return -1;
    }

    int need_authorization = 0;

    if (load_token() != 0)
    {
        need_authorization = 1;
    }
    else if (time(NULL) >= expires_at - 60)
    {
        /*
         * Refresh token 60 seconds before expiration
         * to avoid using a token about to expire.
         */

        printf("Access token expired. Refreshing...\n");

        if (auth_refresh_token() != 0)
        {
            printf("Stored token is invalid. Authorizing again...\n");
            need_authorization = 1;
        }
    }

    if (need_authorization && oauth_authorize() != 0)
    {
        return -1;
    }

    return 0;
}

/* -------------------------------------------------- */
/* Get valid access token                             */
/* -------------------------------------------------- */

int auth_get_access_token(char *token, int size)
{
    if (token == NULL || size <= 0)
    {
        return -1;
    }

    if (time(NULL) >= expires_at - 60)
    {
        if (auth_refresh_token() != 0)
        {
            return -1;
        }
    }

    if (strlen(access_token) >= (size_t)size)
    {
        fprintf(stderr,
                "Token buffer too small\n");

        return -1;
    }

    snprintf(
        token,
        size,
        "%s",
        access_token
    );

    return 0;
}

/* -------------------------------------------------- */
/* Setup authentication                               */
/* -------------------------------------------------- */

int auth_setup(void)
{
    if (config_init() != 0)
    {
        return -1;
    }

    printf("Dailylog authentication setup\n");
    printf("--------------------------------\n");

    if (load_credentials() != 0)
    {
        printf("\nCreate this file:\n%s\n",
               config_get_credentials_path());

        printf("\nExample:\n");

        printf(
            "{\n"
            "    \"client_id\": \"YOUR_CLIENT_ID\",\n"
            "    \"client_secret\": \"YOUR_CLIENT_SECRET\"\n"
            "}\n"
        );

        return -1;
    }

    if (load_token() != 0)
    {
        printf("\nNo token.json found. Authorizing in the browser...\n");

        return oauth_authorize() == 0 ? 0 : -1;
    }

    printf("\nCredentials loaded successfully.\n");

    if (auth_refresh_token() != 0)
    {
        printf("\nStored token is invalid. Authorizing again...\n");

        return oauth_authorize() == 0 ? 0 : -1;
    }

    printf("\nAuthentication successful!\n");

    return 0;
}
