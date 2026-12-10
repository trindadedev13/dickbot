#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cjson/cJSON.h>
#include <curl/curl.h>
#include <sqlite3.h>

// Indicates that the values returned must be free().
#define _MustFree __attribute ((ownership_returns (malloc)))

/**** TELEGRAM     API     ****/
#define TELEGRAM_BASE_URL "https://api.telegram.org"

/**
 * Below there's the types used in the API.
 * Notes:
 *  _Nullable fields are optional, so they may be NULL, or not, LOL.
 */

/**
 * Represents an instance of the API
 * You MUST use it with
 *   @init_telegram_api and @deinit_telegram_api
 */
struct telegram_api_t
{
    CURL *curl;
    char *token;
};

/** Represents User object from Telegram API */
struct telegram_user_t
{
    struct cJSON *_Nonnull data;

    int64_t id;

    char *_Nullable username;
    char *_Nullable first_name;
    char *_Nullable last_name;
};

/** Represents Message object from Telegram API */
struct telegram_message_t
{
    struct cJSON *_Nonnull data;
    int64_t id;
    int64_t chat_id;

    char *_Nullable text;
    struct telegram_message_t *_Nullable reply_to;
    struct telegram_user_t *_Nullable from;
};

/** Represents Update object from Telegram API */
struct telegram_update_t
{
    struct cJSON *_Nonnull data;
    int64_t id;

    struct telegram_message_t *_Nullable message;
};

// curl stuff
struct buffer_t
{
    char *data;
    size_t size;
};

/**
 * Initializes the Telegram API stuff.
 *
 * initializes Curl and stores a copy of bot_token
 *
 * @api:   instance to be initialized
 * @token: your bot token
 */
static bool
init_telegram_api (struct telegram_api_t *api, const char *token)
{
    if (!token)
        return false;

    api->curl = curl_easy_init ();
    api->token = strdup (token);

    return true;
}

/**
 * Cleanup telegram api stuff
 *
 * Cleanup curl and free the token.
 *
 * @api: instance to be cleaned up
 */
static bool
deinit_telegram_api (struct telegram_api_t *api)
{
    if (!api || !api->token || !api->curl)
        return false;

    curl_easy_cleanup (api->curl);
    free (api->token);
    api->curl = NULL;
    api->token = NULL;
    return true;
}

// curl stuff
static size_t
_write_callback (void *contents, size_t size, size_t nmemb, void *udata)
{
    size_t total = size * nmemb;
    struct buffer_t *buf = udata;
    char *data = realloc (buf->data, buf->size + total + 1);
    if (!data)
        return 0;
    buf->data = data;
    memcpy (buf->data + buf->size, contents, total);
    buf->size += total;
    buf->data[buf->size] = '\0';
    return total;
}

/**
 * Returns the full telegram bot api URL.
 *
 * @dest:      where to store the URL.
 * @dest_size: size of @dest.
 * @token:     your bot token
 * @endpoint   the method you wanna call, i.e: "/getUpdates".
 */
static bool
get_telegram_url_for (char *dest, size_t dest_size, const char *token,
                      const char *endpoint)
{
    if (!dest || dest_size == 0 || !token || !endpoint)
        return false;

    if (snprintf (dest, dest_size, TELEGRAM_BASE_URL "/bot%s%s", token,
                  endpoint)
        < 0)
        return false;
    return true;
}

/**
 * Telegram API base Request function.
 * it's the boilerplate for making any request to telegram bot api.
 *
 * @api:      current telegram api instance.
 * @endpoint: which method from api you want call, i.e: "/getUpdates"
 * @params:   the params for that method
 */
static cJSON *
tg_request (struct telegram_api_t *api, const char *endpoint,
            struct cJSON const *params)
{
    char url[256] = { 0 };
    if (!get_telegram_url_for (url, sizeof url, api->token, endpoint))
        return NULL;

    if (!cJSON_IsObject (params))
        return NULL;

    char *body = NULL;
    size_t body_size = 0;
    struct cJSON *item = NULL;
    cJSON_ArrayForEach (item, params)
    {
        char *key = curl_easy_escape (api->curl, item->string, 0);
        char *value = NULL;
        if (!key)
            goto err;
        if (cJSON_IsString (item))
        {
            value = curl_easy_escape (api->curl, item->valuestring, 0);
        }
        else
        {
            char *raw = cJSON_PrintUnformatted (item);
            if (raw)
            {
                value = curl_easy_escape (api->curl, raw, 0);
                cJSON_free (raw);
            }
        }

        if (!value)
        {
            curl_free (key);
            goto err;
        }

        size_t len = strlen (key) + strlen (value) + 2;
        char *newbody = realloc (body, body_size + len + 1);
        if (!newbody)
        {
            curl_free (key);
            curl_free (value);
            goto err;
        }
        body = newbody;
        snprintf (body + body_size, len + 1, "%s%s=%s", body_size ? "&" : "",
                  key, value);
        body_size += strlen (body + body_size);
        curl_free (key);
        curl_free (value);
    }

    struct buffer_t response = { 0 };

    curl_easy_reset (api->curl);
    curl_easy_setopt (api->curl, CURLOPT_URL, url);
    curl_easy_setopt (api->curl, CURLOPT_POST, 1L);
    curl_easy_setopt (api->curl, CURLOPT_POSTFIELDS, body ? body : "");
    curl_easy_setopt (api->curl, CURLOPT_POSTFIELDSIZE_LARGE,
                      (curl_off_t)body_size);
    curl_easy_setopt (api->curl, CURLOPT_WRITEFUNCTION, _write_callback);
    curl_easy_setopt (api->curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt (api->curl, CURLOPT_TIMEOUT, 70L);

    CURLcode result = curl_easy_perform (api->curl);
    if (result != CURLE_OK)
        goto err;

    long status_code = 0;
    curl_easy_getinfo (api->curl, CURLINFO_RESPONSE_CODE, &status_code);
    if (status_code != 200)
        goto err;

    struct cJSON *json = cJSON_Parse (response.data ? response.data : "");
    if (!json)
        goto err;

    struct cJSON *ok = cJSON_GetObjectItemCaseSensitive (json, "ok");
    if (!cJSON_IsTrue (ok))
    {
        struct cJSON *desc
            = cJSON_GetObjectItemCaseSensitive (json, "description");
        fprintf (stderr, "Telegram API Error: %s\n",
                 (cJSON_IsString (desc)) ? desc->valuestring : "Unk err");
        cJSON_Delete (json);
        goto err;
    }

    struct cJSON *tgres
        = cJSON_DetachItemFromObjectCaseSensitive (json, "result");
    if (!tgres)
        goto err;

    cJSON_Delete (json);
    free (body);
    free (response.data);
    return tgres;

err:
    free (body);
    free (response.data);
    return NULL;
}

/**
 * Get's the updates from your bot
 * NOTE: fow now, it only supports message updates
 *
 * @api:     current telegram api instance
 * @offset:  id of the first update to be returned.
 * @timeout: timeout in seconds for long polling
 */
static struct cJSON *
tg_get_updates_raw (struct telegram_api_t *_Nonnull api, int64_t offset,
                    int timeout)
{
    struct cJSON *params = cJSON_CreateObject ();
    cJSON_AddNumberToObject (params, "offset", offset);
    cJSON_AddNumberToObject (params, "timeout", timeout);

    struct cJSON *allowed_updates
        = cJSON_AddArrayToObject (params, "allowed_updates");
    cJSON_AddItemToArray (allowed_updates, cJSON_CreateString ("message"));

    return tg_request (api, "/getUpdates", params);
}

/** Send's a message as bot
 *
 * @api:      current telegram api instance
 * @text:     message content
 * @chat_id:  chat where it should be sent
 * @reply_id: message id to be replied (if you don't want reply, set it to 0)
 */
static struct cJSON *
tg_send_message_raw (struct telegram_api_t *_Nonnull api,
                     const char *_Nonnull text, int64_t chat_id,
                     int64_t reply_id)
{
    if (!api || !text || chat_id == 0)
        return false;

    struct cJSON *params = cJSON_CreateObject ();
    cJSON_AddStringToObject (params, "text", text);
    cJSON_AddNumberToObject (params, "chat_id", chat_id);

    // no reply message, just send plain
    if (reply_id == 0)
        goto end;

    // add message_id to reply_paramethers
    struct cJSON *reply_params
        = cJSON_AddObjectToObject (params, "reply_parameters");
    cJSON_AddNumberToObject (reply_params, "message_id", reply_id);

end:
    return tg_request (api, "/sendMessage", params);
}

/**
 * Parses the user structure from Telegram API
 *
 * @user       : the dest, where the parsing result will be placed.
 * @user_item: : raw json to be parsed.
 */
// TODO: Add cleanup function
static bool
tg_parse_user (struct telegram_user_t *_Nonnull user,
               struct cJSON *_Nonnull user_item)
{
    if (!user || !user_item)
        return false;

    struct cJSON *usr_id_item
        = cJSON_GetObjectItemCaseSensitive (user_item, "id");
    if (!usr_id_item)
        return false;
    user->id = cJSON_GetNumberValue (usr_id_item);

    struct cJSON *usr_name_item
        = cJSON_GetObjectItemCaseSensitive (user_item, "username");
    if (usr_name_item)
        user->username = cJSON_GetStringValue (usr_name_item);

    struct cJSON *usr_firstname_item
        = cJSON_GetObjectItemCaseSensitive (user_item, "first_name");
    if (usr_firstname_item)
        user->first_name = cJSON_GetStringValue (usr_firstname_item);

    struct cJSON *usr_lastname_item
        = cJSON_GetObjectItemCaseSensitive (user_item, "last_name");
    if (usr_lastname_item)
        user->last_name = cJSON_GetStringValue (usr_lastname_item);

    return true;
}

/**
 * Parses the message structure from Telegram API Response.
 *
 * @message:      the dest, where the parsing result will be placed.
 * @message_item: raw json to be parsed.
 */
// TODO: Add cleanup function
static bool
tg_parse_message (struct telegram_message_t *_Nonnull message,
                  struct cJSON *_Nonnull message_item)
{
    if (!message || !message_item)
        return false;

    message->data = message_item;

    struct cJSON *msg_id_item
        = cJSON_GetObjectItemCaseSensitive (message_item, "message_id");
    if (!msg_id_item)
        return false;
    message->id = cJSON_GetNumberValue (msg_id_item);

    // message.chat
    struct cJSON *msg_chat_item
        = cJSON_GetObjectItemCaseSensitive (message_item, "chat");
    if (!msg_chat_item)
        return false;

    // chat.id
    struct cJSON *msg_chat_id_item
        = cJSON_GetObjectItemCaseSensitive (msg_chat_item, "id");
    if (!msg_chat_id_item)
        return false;
    message->chat_id = cJSON_GetNumberValue (msg_chat_id_item);

    // here we have the entire message replied
    struct cJSON *msg_reply_to_item
        = cJSON_GetObjectItemCaseSensitive (message_item, "reply_to_message");
    if (msg_reply_to_item)
    {
        message->reply_to = malloc (sizeof *message->reply_to);
        if (!tg_parse_message (message->reply_to, msg_reply_to_item))
            free (message->reply_to);
    }

    struct cJSON *msg_text_item
        = cJSON_GetObjectItemCaseSensitive (message_item, "text");
    if (msg_text_item)
    {
        // idk if i need to free it
        message->text = cJSON_GetStringValue (msg_text_item);
    }

    struct cJSON *msg_from_item
        = cJSON_GetObjectItemCaseSensitive (message_item, "from");
    if (msg_from_item)
    {
        message->from = malloc (sizeof *message->from);
        if (tg_parse_user (message->from, msg_from_item))
            free (message->from);
    }

    return true;
}

/**
 * Parses the update structure from Telegram API Response.
 *
 * @update:      the dest, where the parsing result will be placed.
 * @update_item: raw json to be parsed.
 */
// TODO: Add cleanup function
static bool
tg_parse_update (struct telegram_update_t *_Nonnull update,
                 struct cJSON *_Nonnull update_item)
{
    if (!update || !update_item)
        return false;

    update->data = update_item;
    update->message = NULL;

    struct cJSON *upd_id_item
        = cJSON_GetObjectItemCaseSensitive (update_item, "update_id");
    update->id = cJSON_GetNumberValue (upd_id_item);

    struct cJSON *upd_message_item
        = cJSON_GetObjectItemCaseSensitive (update_item, "message");
    if (upd_message_item)
    {
        update->message = malloc (sizeof *update->message);
        if (!tg_parse_message (update->message, upd_message_item))
            free (update->message);
    }
    return true;
}

/**** END TELEGRAM API ****/

/**** START DATABASE ****/

struct dick_database_t
{
    sqlite3 *_Nonnull sqlite;    // sqlite3 database
    char *_Nonnull db_filename;  // i.e.: users.db
    char *_Nonnull sql_filename; // i.e.: users.sql

    // github integration
    CURL *_Nonnull curl;
    char *_Nonnull github_token;  // github token for push
    char github_sqlfile_url[512]; // @sql_file url in github api
};

// represents the user in database
struct dick_user_t
{
    int64_t id;
    int64_t size;
    int64_t last_grow;
};

/**
 * Initialites the database instance.
 *
 * @db:           dick database instance to be initialized
 * @db_filename:  .db file to be used
 *
 * NOTE : arguments below are for github integration
 * @sql_filename:      .sql file to be used
 * @github_token:      your github account with access to @github_repo_name
 * @github_repo_owner: your username where the repository is located
 * @github_repo_name:  repository name
 */
static bool
init_db (struct dick_database_t *_Nonnull db, const char *_Nonnull db_filename,
         const char *_Nonnull sql_filename, const char *_Nonnull github_token,
         const char *_Nonnull github_repo_owner,
         const char *_Nonnull github_repo_name)
{
    if (!db || !db_filename || !sql_filename || !github_token
        || !github_repo_owner || !github_repo_name)
        return false;

    db->db_filename = strdup (db_filename);
    db->sql_filename = strdup (sql_filename);

    sqlite3_open (db->db_filename, &db->sqlite);

    char *error = NULL;
    sqlite3_exec (db->sqlite,
                  "CREATE TABLE IF NOT EXISTS users("
                  "id        INTEGER PRIMARY KEY, "
                  "size      INTEGER NOT NULL DEFAULT 0,"
                  "last_grow INTEGER NOT NULL DEFAULT 0);",
                  0, 0, &error);
    if (error)
    {
        fprintf (stderr, "sqlite3 error: %s\n", error);
        return false;
    }

    if (!(db->curl = curl_easy_init ()))
    {
        fprintf (stderr, "curl error: can't initialize CURL easy.\n");
        return false;
    }

    db->github_token = strdup (github_token);
    snprintf (db->github_sqlfile_url, sizeof db->github_sqlfile_url,
              "https://api.github.com/repos/%s/%s/contents/%s",
              github_repo_owner, github_repo_name, sql_filename);

    return true;
}

// Closes the database stuff
static void
deinit_db (struct dick_database_t *_Nonnull db)
{
    if (!db)
        return;
    if (db->sqlite)
        sqlite3_close (db->sqlite);
    if (db->db_filename)
        free (db->db_filename);
    if (db->sql_filename)
        free (db->sql_filename);
    if (db->curl)
        curl_easy_cleanup (db->curl);
    if (db->github_token)
        free (db->github_token);
}

// curl stuff
static size_t
_write_file_callback (void *contents, size_t size, size_t nmemb, void *udata)
{
    return fwrite (contents, size, nmemb, udata);
}

/**
 * Download's the database .sql from github
 * and converts to .db
 *
 * @db: current dick database instance
 */
static bool
download_db (struct dick_database_t *_Nonnull db)
{
    if (!db || !db->curl || !db->db_filename || !db->sql_filename
        || !db->github_token)
        return false;

    FILE *sql_file = fopen (db->sql_filename, "w+");
    if (!sql_file)
    {
        fprintf (stderr, "fopen(sql_file) error: %s\n", strerror (errno));
        return false;
    }

    // auth header
    char auth_h[256] = { 0 };
    snprintf (auth_h, sizeof auth_h, "Authorization: Bearer %s",
              db->github_token);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append (headers, auth_h);
    headers
        = curl_slist_append (headers, "Accept: application/vnd.github.raw");
    headers = curl_slist_append (headers, "User-Agent: DickBot");

    curl_easy_setopt (db->curl, CURLOPT_URL, db->github_sqlfile_url);
    curl_easy_setopt (db->curl, CURLOPT_WRITEFUNCTION, _write_file_callback);
    curl_easy_setopt (db->curl, CURLOPT_WRITEDATA, sql_file);
    curl_easy_setopt (db->curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt (db->curl, CURLOPT_USERAGENT, "DickBot");

    CURLcode res;
    res = curl_easy_perform (db->curl);

    long res_code = 0;

    curl_easy_getinfo (db->curl, CURLINFO_RESPONSE_CODE, &res_code);
    fclose (sql_file);
    curl_easy_reset (db->curl);
    curl_slist_free_all (headers);

    if (res_code != 200)
    {
        fprintf (stderr,
                 "download error: could not download database, status: %ld.\n",
                 res_code);
        return false;
    }
    // .sql -> .db
    char cmd[512] = { 0 };
    snprintf (cmd, sizeof cmd, "rm -rf %s && sqlite3 %s < %s", db->db_filename,
              db->db_filename, db->sql_filename);

    sqlite3_close (db->sqlite);
    db->sqlite = NULL;
    int ok = (system (cmd) == 0);
    sqlite3_open (db->db_filename, &db->sqlite);
    return ok;
}

// totally not writted by me, just copy-paste from another code
static char *_MustFree
base64_encode (const unsigned char *_Nonnull data, size_t data_len)
{
    static const char encoding_table[]
        = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    size_t encoded_len = 4 * ((data_len + 2) / 3);
    char *encoded_data = malloc (encoded_len + 1);

    for (size_t i = 0, j = 0; i < data_len;)
    {
        uint32_t octet_a = i < data_len ? data[i++] : 0;
        uint32_t octet_b = i < data_len ? data[i++] : 0;
        uint32_t octet_c = i < data_len ? data[i++] : 0;

        uint32_t triple = (octet_a << 16) + (octet_b << 8) + octet_c;

        encoded_data[j++] = encoding_table[(triple >> 18) & 0x3F];
        encoded_data[j++] = encoding_table[(triple >> 12) & 0x3F];
        encoded_data[j++] = encoding_table[(triple >> 6) & 0x3F];
        encoded_data[j++] = encoding_table[triple & 0x3F];
    }

    for (size_t i = 0; i < (3 - data_len % 3) % 3; i++)
        encoded_data[encoded_len - 1 - i] = '=';
    encoded_data[encoded_len] = '\0';

    return encoded_data;
}

/**
 * Read's the file bytes and encodes to base64.
 *
 * @filename: the file to be read.
 * @returns: encoded data, must be freed.
 */
static char *_MustFree
read_file_base64 (const char *_Nonnull filename)
{
    if (!filename)
        return NULL;

    FILE *file = fopen (filename, "r+");
    if (!file)
    {
        fprintf (stderr, "fopen(%s) error: %s\n", filename, strerror (errno));
        return NULL;
    }

    fseek (file, 0, SEEK_END);
    size_t len = ftell (file);
    rewind (file);

    char *buf = malloc (len);
    if (!buf)
    {
        fprintf (stderr, "malloc error: %s\n", strerror (errno));
        fclose (file);
        return NULL;
    }

    if (fread (buf, 1, len, file) <= 0)
    {
        fprintf (stderr, "fread(%s) error: %s\n", filename, strerror (errno));
        fclose (file);
        free (buf);
        return NULL;
    }

    fclose (file);

    char *encoded = base64_encode ((const unsigned char *)buf, len);
    free (buf);
    return encoded;
}

/**
 * Dump's the database (.db) into a sql file.
 *
 * @db_filename:  input file
 * @sql_filename: out file
 */
static bool
dump_sql (const char *_Nonnull db_filename, const char *_Nonnull sql_filename)
{
    if (!db_filename || !sql_filename)
        return false;

    char cmd[256] = { 0 };
    snprintf (cmd, sizeof cmd, "sqlite3 %s .dump > %s", db_filename,
              sql_filename);

    return (system (cmd) == 0);
}

/**
 * Get's the sha of .sql file of database from github.
 *
 * @db: current dick database instance
 *
 * @returns the sha, must be freed
 */
static char *_MustFree
get_sql_file_sha (struct dick_database_t *_Nonnull db)
{
    if (!db || !db->curl || !db->db_filename || !db->sql_filename
        || !db->github_token)
        return false;

    // auth header
    char auth_h[256] = { 0 };
    snprintf (auth_h, sizeof auth_h, "Authorization: Bearer %s",
              db->github_token);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append (headers, auth_h);
    headers = curl_slist_append (headers, "User-Agent: DickBot");

    struct buffer_t response = { 0 };
    curl_easy_setopt (db->curl, CURLOPT_URL, db->github_sqlfile_url);
    curl_easy_setopt (db->curl, CURLOPT_WRITEFUNCTION, _write_callback);
    curl_easy_setopt (db->curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt (db->curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt (db->curl, CURLOPT_USERAGENT, "DickBot");
    CURLcode res;
    res = curl_easy_perform (db->curl);
    long res_code = 0;
    curl_easy_getinfo (db->curl, CURLINFO_RESPONSE_CODE, &res_code);
    curl_easy_reset (db->curl);
    curl_slist_free_all (headers);

    struct cJSON *json = cJSON_Parse (response.data);
    if (!json)
    {
        fprintf (stderr, "cJSON error: failed to parse response.\n");
        free (response.data);
        goto err;
    }

    struct cJSON *sha_item = cJSON_GetObjectItemCaseSensitive (json, "sha");
    if (!sha_item)
    {
        fprintf (stderr, "cJSON error: no field 'sha' in json response.\n");
        goto err;
    }

    return strdup (cJSON_GetStringValue (sha_item));
err:
    if (json)
        cJSON_Delete (json);
    if (response.data)
        free (response.data);
    return NULL;
}

/**
 * Upload's the database sql file.
 *
 * @db:             current dick database instance
 * @commit_message: the message to be used in the github commit
 */
static bool
upload_database (struct dick_database_t *_Nonnull db,
                 const char *_Nonnull commit_message)
{
    if (!db || !db->db_filename || !db->sql_filename || !db->github_token)
        return false;

    if (!dump_sql (db->db_filename, db->sql_filename))
    {
        fprintf (stderr, "error: failed to dump sql.\n");
        return false;
    }

    char *content = read_file_base64 (db->sql_filename);
    if (!content)
    {
        fprintf (stderr, "error: failed to read sql file.\n");
        return false;
    }

    char *sha = get_sql_file_sha (db);
    if (!sha)
    {
        fprintf (stderr, "error: failed to get sql file sha.\n");
        free (content);
        return false;
    }

    struct cJSON *fields = cJSON_CreateObject ();
    cJSON_AddStringToObject (fields, "message", commit_message);
    cJSON_AddStringToObject (fields, "content", content);
    cJSON_AddStringToObject (fields, "sha", sha);

    char *fields_str = cJSON_PrintUnformatted (fields);

    char auth_h[256] = { 0 };
    snprintf (auth_h, sizeof auth_h, "Authorization: Bearer %s",
              db->github_token);

    struct curl_slist *headers = NULL;
    headers = curl_slist_append (headers, auth_h);
    headers = curl_slist_append (headers, "User-Agent: DickBot");
    headers = curl_slist_append (headers, "Content-Type: application/json");

    struct buffer_t response = { 0 };
    curl_easy_setopt (db->curl, CURLOPT_URL, db->github_sqlfile_url);
    curl_easy_setopt (db->curl, CURLOPT_CUSTOMREQUEST, "PUT");
    curl_easy_setopt (db->curl, CURLOPT_POSTFIELDS, fields_str);
    curl_easy_setopt (db->curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt (db->curl, CURLOPT_WRITEFUNCTION, _write_callback);
    curl_easy_setopt (db->curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt (db->curl, CURLOPT_USERAGENT, "DickBot");

    CURLcode res;
    res = curl_easy_perform (db->curl);

    long res_code = 0;
    curl_easy_getinfo (db->curl, CURLINFO_RESPONSE_CODE, &res_code);
    curl_easy_reset (db->curl);
    curl_slist_free_all (headers);

    free (response.data);
    free (content);
    cJSON_free (fields_str);
    cJSON_Delete (fields);
    return (res == CURLE_OK && (res_code == 200 || res_code == 201));
}

/**
  * Try to insert an user, and if not insert,
  * it tries to get it.
  *
  * @bot  : current bot instance
  * @user : the user will be inserted, but
            if it already exists, the values
            will be in user placed here.
  */
static bool
get_or_insert_user (struct dick_database_t *_Nonnull db,
                    struct dick_user_t *_Nonnull user)
{
    // before operating the sql, we download latest from github
    if (!download_db (db))
        return false;

    sqlite3_stmt *stmt = NULL;

    // insert
    const char *sql = "INSERT INTO users (id, size, last_grow) "
                      "VALUES (?,?,?) "
                      "ON CONFLICT (id) DO NOTHING;";

    if (sqlite3_prepare_v2 (db->sqlite, sql, -1, &stmt, 0) != SQLITE_OK)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
        return false;
    }

    // bind the VALUES(id, size, last_grow)
    sqlite3_bind_int64 (stmt, 1, user->id);
    sqlite3_bind_int64 (stmt, 2, user->size);
    sqlite3_bind_int64 (stmt, 3, user->last_grow);
    // execute
    if (sqlite3_step (stmt) != SQLITE_DONE)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
        sqlite3_finalize (stmt);
        return false;
    }
    sqlite3_finalize (stmt);
    stmt = NULL;

    // get user by id
    sql = "SELECT id, size, last_grow FROM users WHERE id = ?;";
    if (sqlite3_prepare_v2 (db->sqlite, sql, -1, &stmt, 0) != SQLITE_OK)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
        return false;
    }

    // bind the "WHERE is = user.id"
    sqlite3_bind_int64 (stmt, 1, user->id);
    // execute
    if (sqlite3_step (stmt) != SQLITE_ROW)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
        sqlite3_finalize (stmt);
        return false;
    }

    // place the retrieved values in the user structure
    user->id = sqlite3_column_int64 (stmt, 0);
    user->size = sqlite3_column_int64 (stmt, 1);
    user->last_grow = sqlite3_column_int64 (stmt, 2);
    sqlite3_finalize (stmt);

    // commit changes
    char commit[256] = { 0 };
    snprintf (commit, sizeof commit, "db(users.sql): add user %" PRId64,
              user->id);
    if (!upload_database (db, commit))
        return -1;

    return true;
}

/** Updates the user size and last_grow time.
 *
 * @bot:  current bot instance
 * @user: the user values to be changed, NOTE: id will not be changed.
 */
static bool
update_user (struct dick_database_t *_Nonnull db,
             struct dick_user_t *_Nonnull user)
{
    // before operating the sql, we download latest from github
    if (!download_db (db))
        return false;

    sqlite3_stmt *stmt = NULL;
    const char *sql = "UPDATE users "
                      "SET size = ?, last_grow = ? "
                      "WHERE id = ?;";

    if (sqlite3_prepare_v2 (db->sqlite, sql, -1, &stmt, 0) != SQLITE_OK)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
        return false;
    }

    sqlite3_bind_int64 (stmt, 1, user->size);
    sqlite3_bind_int64 (stmt, 2, user->last_grow);
    /** WHERE  */
    sqlite3_bind_int64 (stmt, 3, user->id);
    bool success = sqlite3_step (stmt) == SQLITE_DONE;
    if (!success)
    {
        fprintf (stderr, "sqlite3 error: %s\n", sqlite3_errmsg (db->sqlite));
    }
    sqlite3_finalize (stmt);

    // commit changes
    char commit[256] = { 0 };
    snprintf (commit, sizeof commit, "db(users.sql): updated user %" PRId64,
              user->id);
    if (!upload_database (db, commit))
        return -1;
    return success;
}

/**** END DATABASE ***/

/**** START BOT ****/
struct dickbot_t
{
    struct telegram_api_t api;
    struct dick_database_t db;
};

#define strcontains(a, b) (strstr (a, b) != NULL)
#define GROW_COOLDOWN (24 * 60 * 60)

/**** START STRINGS ****/
#define PTBR 1

/** Portuguese (Gaucho) */
#ifdef PTBR
#    define STR_CANT_GET_INSERT_AT_DB                                         \
        "Bah não deu pra pegar teu user e nem criar ele no banco de dados, "  \
        "-1000 aura"
// params: size(PRId64)
#    define STR_YOUR_DICK_SIZE "O Tamanho do teu Pau agora é %" PRId64 "cm"
// params: hours(%d), minutes(%d)
#    define STR_YOU_HAVE_TO_WAIT_1                                            \
        "O seu merda, tu nasceu de 6 meses? Espera mais %d:%d ai"
#else
/** English */
#    define STR_CANT_GET_INSERT_AT_DB "Can't insert nor get user in database"
// params: size(PRId64)
#    define STR_YOUR_DICK_SIZE "Your dick size is %" PRId64 "cm"
// params: hours(%d), minutes(%d)
#    define STR_YOU_HAVE_TO_WAIT_1                                            \
        "Hey you idiot you have to wait %d:%d until you can grow again!"
#endif

/**** END STRINGS ****/
/**
 * Process the commands.
 *
 * /grow -> grow your dick
 *
 * @bot:     current instance of dickbot
 * @message: command message to process
 */
static bool
process_message (struct dickbot_t *_Nonnull bot,
                 struct telegram_message_t *_Nonnull message)
{
    if (!message->text || !message->from)
        return false;

    struct telegram_user_t *tg_user = message->from;

    if (strcontains (message->text, "/grow"))
    {
        struct dick_user_t user
            = { .id = tg_user->id, .size = 0, .last_grow = 0 };

        if (!get_or_insert_user (&bot->db, &user))
        {
            tg_send_message_raw (&bot->api, STR_CANT_GET_INSERT_AT_DB,
                                 message->chat_id, message->id);
            return false;
        }

        time_t now = time (NULL);
        int64_t elapsed = (int64_t)now - user.last_grow;
        char msg[256];
        if (user.last_grow == 0 || (elapsed >= GROW_COOLDOWN && elapsed >= 0))
        {
            user.size += 1;
            snprintf (msg, sizeof msg, STR_YOUR_DICK_SIZE, user.size);
            tg_send_message_raw (&bot->api, msg, message->chat_id,
                                 message->id);
            user.last_grow = time (NULL);
            return update_user (&bot->db, &user);
        }

        /** if cooldown not passed yet */
        int64_t remaining = GROW_COOLDOWN - elapsed;
        int hours = (int)(remaining / 3600);
        int minutes = (int)((remaining % 3600) / 60);
        snprintf (msg, sizeof msg, STR_YOU_HAVE_TO_WAIT_1, hours, minutes);
        tg_send_message_raw (&bot->api, msg, message->chat_id, message->id);
    }

    return true;
}

#define FILENAME "db/users"
#define DB_FILENAME FILENAME ".db"
#define SQL_FILENAME FILENAME ".sql"
int
main (void)
{
    char *github_token = getenv ("DICKBOT_GITHUB_TOKEN");
    if (!github_token)
    {
        fprintf (stderr, "error: DICKBOT_GITHUB_TOKEN is not provided.\n");
        return -1;
    }

    char *bot_token = getenv ("DICKBOT_TOKEN");
    if (!bot_token)
    {
        fprintf (stderr, "error: DICKBOT_TOKEN is not provided.\n");
        return -1;
    }

    char *repo_owner = getenv ("DICKBOT_REPO_OWNER");
    if (!repo_owner)
    {
        fprintf (stderr, "error: DICKBOT_REPO_OWNER is not provided.\n");
        return -1;
    }

    char *repo_name = getenv ("DICKBOT_REPO_NAME");
    if (!repo_name)
    {
        fprintf (stderr, "error: DICKBOT_REPO_NAME is not provided.\n");
        return -1;
    }

    struct dickbot_t bot = { 0 };
    int status = 0;
    if (!init_db (&bot.db, DB_FILENAME, SQL_FILENAME, github_token, repo_owner,
                  repo_name))
    {
        fprintf (stderr, "error: failed to init Database.\n");
        status = -1;
        goto end;
    }

    if (!init_telegram_api (&bot.api, bot_token))
    {
        fprintf (stderr, "error: failed to init telegram api.\n");
        status = -1;
        goto end;
    }

    int64_t offset = 0;
    while (1)
    {
        struct cJSON *updates = tg_get_updates_raw (&bot.api, offset, 60);
        struct cJSON *update_item = NULL;
        cJSON_ArrayForEach (update_item, updates)
        {
            struct telegram_update_t update = { 0 };
            if (!tg_parse_update (&update, update_item))
                break;
            offset = update.id + 1;

            if (!update.message)
                continue;

            // this may return false only when the message text or from is null
            process_message (&bot, update.message);
        }
        sleep (2);
    }

end:
    deinit_telegram_api (&bot.api);
    deinit_db (&bot.db);
    return status;
}
/**** END BOT ****/
