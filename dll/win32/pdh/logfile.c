/*
 * PROJECT:     LiberNT Performance Data Helper
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Comma and tab separated counter logs
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdio.h>
#include <stdlib.h>
#include <windows.h>
#include <winperf.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <wine/debug.h>
#include <wine/list.h>

#include "pdh_private.h"

WINE_DEFAULT_DEBUG_CHANNEL(pdh);

#define FIELD_NONE (~(DWORD)0)

struct record
{
    LONGLONG    time;
    const char *text;
    DWORD       len;
};

struct column
{
    const struct counter *counter;
    WCHAR                *path;     /* path of the counter as it was added */
    WCHAR                *instance; /* NULL unless the counter has a wildcard */
    DWORD                 nth;      /* position among instances with this name */
};

struct log
{
    struct list    entry;
    LONG           refs;
    HANDLE         file;
    DWORD          type;
    char           delimiter;
    BOOL           writing;

    /* writing */
    struct query  *query;
    BOOL           user_strings;
    BOOL           header_done;
    DWORD          max_size;
    char          *caption;
    char          *old_header;
    struct column *columns;
    DWORD          column_count;

    /* reading */
    char          *data;
    struct record *records;
    DWORD          record_count;
    WCHAR        **paths;           /* by field number, NULL for fields without a counter */
    DWORD          field_count;
    DWORD         *offsets;
};

struct text
{
    char  *data;
    SIZE_T used;
    SIZE_T allocated;
    BOOL   failed;
};

static struct list open_logs = LIST_INIT( open_logs );

static void append( struct text *text, const char *data, SIZE_T len )
{
    SIZE_T size;
    char *grown;

    if (text->failed) return;
    if (text->allocated - text->used < len)
    {
        size = max( text->allocated * 2, text->used + len + 1024 );
        if (!(grown = realloc( text->data, size )))
        {
            text->failed = TRUE;
            return;
        }
        text->data = grown;
        text->allocated = size;
    }
    memcpy( text->data + text->used, data, len );
    text->used += len;
}

/* line breaks would split the record */
static void append_field( struct text *text, char delimiter, const char *value )
{
    if (delimiter) append( text, &delimiter, 1 );
    append( text, "\"", 1 );
    for (; *value; value++)
    {
        if (*value == '"') append( text, "\"", 1 );
        append( text, *value == '\r' || *value == '\n' ? " " : value, 1 );
    }
    append( text, "\"", 1 );
}

static char *strdup_wa( const WCHAR *text )
{
    int len = WideCharToMultiByte( CP_ACP, 0, text, -1, NULL, 0, NULL, NULL );
    char *result = malloc( len );

    if (result) WideCharToMultiByte( CP_ACP, 0, text, -1, result, len, NULL, NULL );
    return result;
}

static WCHAR *strdup_aw( const char *text )
{
    int len = MultiByteToWideChar( CP_ACP, 0, text, -1, NULL, 0 );
    WCHAR *result = malloc( len * sizeof(WCHAR) );

    if (result) MultiByteToWideChar( CP_ACP, 0, text, -1, result, len );
    return result;
}

static void append_fieldW( struct text *text, char delimiter, const WCHAR *value )
{
    char *valueA = strdup_wa( value );

    if (valueA) append_field( text, delimiter, valueA );
    else text->failed = TRUE;
    free( valueA );
}

/* length of the field at text, with its quotes */
static DWORD field_length( const char *text, DWORD len, char delimiter )
{
    BOOL quoted = FALSE;
    DWORD i;

    for (i = 0; i < len; i++)
    {
        if (text[i] == '"') quoted = !quoted;
        else if (text[i] == delimiter && !quoted) break;
    }
    return i;
}

static char *copy_field( const char *text, DWORD len )
{
    char *result = malloc( len + 1 ), *out = result;
    DWORD i;

    if (!result) return NULL;
    if (len >= 2 && text[0] == '"' && text[len - 1] == '"')
    {
        text++;
        len -= 2;
    }
    for (i = 0; i < len; i++)
    {
        *out++ = text[i];
        if (text[i] == '"' && i + 1 < len && text[i + 1] == '"') i++;
    }
    *out = 0;
    return result;
}

static DWORD log_type_from_header( const char *text, DWORD len )
{
    if (len && *text == '"')
    {
        text++;
        len--;
    }
    if (len < 9) return PDH_LOG_TYPE_UNDEFINED;
    if (!strncmp( text, "(PDH-CSV ", 9 )) return PDH_LOG_TYPE_CSV;
    if (!strncmp( text, "(PDH-TSV ", 9 )) return PDH_LOG_TYPE_TSV;
    return PDH_LOG_TYPE_UNDEFINED;
}

static char log_delimiter( DWORD type )
{
    return type == PDH_LOG_TYPE_TSV ? '\t' : ',';
}

static BOOL parse_time( const char *text, DWORD len, LONGLONG *time )
{
    SYSTEMTIME system = { 0 };
    FILETIME file;
    char buffer[64];

    if (len >= 2 && text[0] == '"')
    {
        text++;
        len -= 2;
    }
    if (len >= sizeof(buffer)) return FALSE;
    memcpy( buffer, text, len );
    buffer[len] = 0;
    if (sscanf( buffer, "%hu/%hu/%hu %hu:%hu:%hu.%hu", &system.wMonth, &system.wDay, &system.wYear, &system.wHour,
                &system.wMinute, &system.wSecond, &system.wMilliseconds ) < 6)
        return FALSE;
    if (!SystemTimeToFileTime( &system, &file )) return FALSE;
    *time = ((LONGLONG)file.dwHighDateTime << 32) | file.dwLowDateTime;
    return TRUE;
}

void log_release( struct log *log )
{
    DWORD i;

    if (!log || --log->refs) return;
    if (log->file != INVALID_HANDLE_VALUE) CloseHandle( log->file );
    for (i = 0; i < log->column_count; i++)
    {
        free( log->columns[i].path );
        free( log->columns[i].instance );
    }
    if (log->paths) for (i = 0; i < log->field_count; i++) free( log->paths[i] );
    free( log->columns );
    free( log->paths );
    free( log->offsets );
    free( log->records );
    free( log->data );
    free( log->caption );
    free( log->old_header );
    free( log );
}

static struct log *create_log( void )
{
    struct log *log;

    if (!(log = calloc( 1, sizeof(*log) ))) return NULL;
    log->refs = 1;
    log->file = INVALID_HANDLE_VALUE;
    return log;
}

/* caller must hold pdh_handle_cs */
static struct log *find_log( PDH_HLOG handle )
{
    struct log *log;

    LIST_FOR_EACH_ENTRY( log, &open_logs, struct log, entry )
        if (log == handle) return log;
    return NULL;
}

struct log *log_from_handle( PDH_HLOG handle )
{
    struct log *log = find_log( handle );

    if (!log || log->writing) return NULL;
    log->refs++;
    return log;
}

static PDH_STATUS read_file( HANDLE file, char **data, DWORD *size )
{
    LARGE_INTEGER length;
    DWORD read;

    if (!GetFileSizeEx( file, &length ) || length.QuadPart >= MAXLONG) return PDH_LOG_FILE_OPEN_ERROR;
    if (!(*data = malloc( length.u.LowPart + 1 ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    if (!ReadFile( file, *data, length.u.LowPart, &read, NULL ))
    {
        free( *data );
        *data = NULL;
        return PDH_LOG_FILE_OPEN_ERROR;
    }
    (*data)[read] = 0;
    *size = read;
    return ERROR_SUCCESS;
}

static DWORD line_length( const char *text, DWORD len )
{
    DWORD i;

    for (i = 0; i < len && text[i] != '\n'; i++) ;
    return i;
}

static PDH_STATUS parse_header( struct log *log, const char *text, DWORD len )
{
    DWORD pos, length, field;
    char *path;

    if (!(log->type = log_type_from_header( text, len ))) return PDH_UNKNOWN_LOG_FORMAT;
    log->delimiter = log_delimiter( log->type );
    for (pos = 0; pos <= len; pos += length + 1)
    {
        length = field_length( text + pos, len - pos, log->delimiter );
        log->field_count++;
    }
    if (!(log->paths = calloc( log->field_count, sizeof(*log->paths) )) ||
        !(log->offsets = calloc( log->field_count, sizeof(*log->offsets) )))
        return PDH_MEMORY_ALLOCATION_FAILURE;
    for (pos = field = 0; field < log->field_count; pos += length + 1, field++)
    {
        length = field_length( text + pos, len - pos, log->delimiter );
        if (!field) continue;
        if (!(path = copy_field( text + pos, length ))) return PDH_MEMORY_ALLOCATION_FAILURE;
        if (*path == '\\' && !(log->paths[field] = strdup_aw( path )))
        {
            free( path );
            return PDH_MEMORY_ALLOCATION_FAILURE;
        }
        free( path );
    }
    return ERROR_SUCCESS;
}

static PDH_STATUS parse_log( struct log *log, DWORD size )
{
    DWORD pos, length, trimmed, allocated = 0;
    struct record *grown;
    PDH_STATUS ret;
    LONGLONG time;

    for (pos = 0; pos < size; pos += length + 1)
    {
        length = trimmed = line_length( log->data + pos, size - pos );
        if (trimmed && log->data[pos + trimmed - 1] == '\r') trimmed--;
        if (!pos)
        {
            if ((ret = parse_header( log, log->data, trimmed ))) return ret;
            continue;
        }
        if (!parse_time( log->data + pos, field_length( log->data + pos, trimmed, log->delimiter ), &time )) continue;
        if (log->record_count == allocated)
        {
            allocated = max( allocated * 2, 256 );
            if (!(grown = realloc( log->records, allocated * sizeof(*grown) ))) return PDH_MEMORY_ALLOCATION_FAILURE;
            log->records = grown;
        }
        log->records[log->record_count].time = time;
        log->records[log->record_count].text = log->data + pos;
        log->records[log->record_count].len = trimmed;
        log->record_count++;
    }
    return log->type ? ERROR_SUCCESS : PDH_UNKNOWN_LOG_FORMAT;
}

PDH_STATUS log_open_file( const WCHAR *name, struct log **result )
{
    struct log *log;
    PDH_STATUS ret;
    DWORD size;

    if (!(log = create_log())) return PDH_MEMORY_ALLOCATION_FAILURE;
    log->file = CreateFileW( name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL, NULL );
    if (log->file == INVALID_HANDLE_VALUE)
    {
        ret = GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ?
              PDH_FILE_NOT_FOUND : PDH_LOG_FILE_OPEN_ERROR;
        log_release( log );
        return ret;
    }
    if ((ret = read_file( log->file, &log->data, &size )) || (ret = parse_log( log, size )))
    {
        log_release( log );
        return ret;
    }
    *result = log;
    return ERROR_SUCCESS;
}

static PDH_STATUS open_log_for_reading( const WCHAR *name, PDH_HLOG *handle )
{
    struct log *log;
    PDH_STATUS ret;

    if ((ret = log_open_file( name, &log ))) return ret;
    EnterCriticalSection( &pdh_handle_cs );
    list_add_tail( &open_logs, &log->entry );
    LeaveCriticalSection( &pdh_handle_cs );
    *handle = log;
    return ERROR_SUCCESS;
}

/* keeps the counter columns of the log that is continued */
static PDH_STATUS read_old_header( struct log *log )
{
    DWORD size, len, first;
    PDH_STATUS ret;
    char *data;

    if ((ret = read_file( log->file, &data, &size ))) return ret;
    if (size)
    {
        len = line_length( data, size );
        if (len && data[len - 1] == '\r') len--;
        if (log_type_from_header( data, len ) != log->type)
        {
            free( data );
            return PDH_UNKNOWN_LOG_FORMAT;
        }
        first = field_length( data, len, log->delimiter );
        if ((log->old_header = malloc( len - first + 1 )))
        {
            memcpy( log->old_header, data + first, len - first );
            log->old_header[len - first] = 0;
        }
        else ret = PDH_MEMORY_ALLOCATION_FAILURE;
    }
    free( data );
    return ret;
}

static PDH_STATUS open_log_for_writing( const WCHAR *name, DWORD access, DWORD type, struct query *query,
                                        DWORD max_size, const WCHAR *caption, PDH_HLOG *handle )
{
    DWORD disposition, error;
    struct log *log;
    PDH_STATUS ret = ERROR_SUCCESS;

    switch (access & PDH_LOG_CREATE_MASK)
    {
    case PDH_LOG_CREATE_NEW:    disposition = CREATE_NEW; break;
    case PDH_LOG_CREATE_ALWAYS: disposition = CREATE_ALWAYS; break;
    case PDH_LOG_OPEN_EXISTING:
    case PDH_LOG_OPEN_ALWAYS:   disposition = OPEN_ALWAYS; break;
    default: return PDH_INVALID_ARGUMENT;
    }
    if (type == PDH_LOG_TYPE_BINARY || type == PDH_LOG_TYPE_SQL)
    {
        FIXME( "log type %lu is not supported\n", type );
        return PDH_NOT_IMPLEMENTED;
    }
    if ((type != PDH_LOG_TYPE_CSV && type != PDH_LOG_TYPE_TSV) || (access & PDH_LOG_OPT_CIRCULAR))
        return PDH_INVALID_ARGUMENT;
    if (!query || query->magic != PDH_MAGIC_QUERY) return PDH_INVALID_HANDLE;

    if (!(log = create_log())) return PDH_MEMORY_ALLOCATION_FAILURE;
    log->writing = TRUE;
    log->type = type;
    log->delimiter = log_delimiter( type );
    log->query = query;
    log->user_strings = (access & PDH_LOG_OPT_USER_STRING) != 0;
    log->max_size = max_size;
    if (caption && !(log->caption = strdup_wa( caption )))
    {
        log_release( log );
        return PDH_MEMORY_ALLOCATION_FAILURE;
    }
    log->file = CreateFileW( name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, NULL, disposition,
                             FILE_ATTRIBUTE_NORMAL, NULL );
    error = GetLastError();
    if (log->file == INVALID_HANDLE_VALUE)
        ret = error == ERROR_FILE_EXISTS ? PDH_FILE_ALREADY_EXISTS : PDH_LOG_FILE_CREATE_ERROR;
    else if (disposition == OPEN_ALWAYS)
        ret = read_old_header( log );
    if (ret)
    {
        log_release( log );
        return ret;
    }
    list_add_tail( &open_logs, &log->entry );
    *handle = log;
    return ERROR_SUCCESS;
}

/***********************************************************************
 *              PdhOpenLogW   (PDH.@)
 */
PDH_STATUS WINAPI PdhOpenLogW( LPCWSTR name, DWORD access, LPDWORD type, PDH_HQUERY query, DWORD max_size,
                               LPCWSTR caption, PDH_HLOG *handle )
{
    PDH_STATUS ret;
    PDH_HLOG opened;

    TRACE( "%s %#lx %p %p %lu %s %p\n", debugstr_w(name), access, type, query, max_size, debugstr_w(caption), handle );

    if (!name || !*name || !type || !handle) return PDH_INVALID_ARGUMENT;
    switch (access & PDH_LOG_ACCESS_MASK)
    {
    case PDH_LOG_READ_ACCESS:
        if ((access & PDH_LOG_CREATE_MASK) != PDH_LOG_OPEN_EXISTING) return PDH_INVALID_ARGUMENT;
        if (*type == PDH_LOG_TYPE_SQL) return PDH_NOT_IMPLEMENTED;
        if ((ret = open_log_for_reading( name, &opened ))) return ret;
        *type = ((struct log *)opened)->type;
        break;

    case PDH_LOG_WRITE_ACCESS:
        EnterCriticalSection( &pdh_handle_cs );
        ret = open_log_for_writing( name, access, *type, query, max_size, caption, &opened );
        LeaveCriticalSection( &pdh_handle_cs );
        if (ret) return ret;
        break;

    default:
        return PDH_INVALID_ARGUMENT;
    }
    *handle = opened;
    return ERROR_SUCCESS;
}

/***********************************************************************
 *              PdhOpenLogA   (PDH.@)
 */
PDH_STATUS WINAPI PdhOpenLogA( LPCSTR name, DWORD access, LPDWORD type, PDH_HQUERY query, DWORD max_size,
                               LPCSTR caption, PDH_HLOG *handle )
{
    WCHAR *nameW, *captionW = NULL;
    PDH_STATUS ret = PDH_MEMORY_ALLOCATION_FAILURE;

    if (!name) return PDH_INVALID_ARGUMENT;
    if ((nameW = strdup_aw( name )) && (!caption || (captionW = strdup_aw( caption ))))
        ret = PdhOpenLogW( nameW, access, type, query, max_size, captionW, handle );
    free( nameW );
    free( captionW );
    return ret;
}

static BOOL add_column( struct log *log, const struct counter *counter, const WCHAR *instance, DWORD nth )
{
    struct column *grown, *column;

    if (!(grown = realloc( log->columns, (log->column_count + 1) * sizeof(*grown) ))) return FALSE;
    log->columns = grown;
    column = &log->columns[log->column_count];
    column->counter = counter;
    column->nth = nth;
    column->instance = NULL;
    if (!(column->path = _wcsdup( counter->path )) || (instance && !(column->instance = _wcsdup( instance ))))
    {
        free( column->path );
        return FALSE;
    }
    log->column_count++;
    return TRUE;
}

static PDH_FMT_COUNTERVALUE_ITEM_W *get_instances( struct counter *counter, DWORD *count )
{
    PDH_FMT_COUNTERVALUE_ITEM_W *items;
    DWORD size = 0;

    *count = 0;
    if (PdhGetFormattedCounterArrayW( counter, PDH_FMT_DOUBLE, &size, count, NULL ) != PDH_MORE_DATA ||
        !(items = malloc( size )))
        return NULL;
    if (PdhGetFormattedCounterArrayW( counter, PDH_FMT_DOUBLE, &size, count, items ))
    {
        free( items );
        *count = 0;
        return NULL;
    }
    return items;
}

static DWORD count_name( const PDH_FMT_COUNTERVALUE_ITEM_W *items, DWORD count, const WCHAR *name )
{
    DWORD i, found = 0;

    for (i = 0; i < count; i++) if (!wcscmp( items[i].szName, name )) found++;
    return found;
}

static void append_path( struct text *text, char delimiter, const struct counter *counter, const struct column *column )
{
    const struct parsed_counter_path *path = &counter->parsed;
    const WCHAR *instance = column->instance ? column->instance : path->instance;
    SIZE_T instance_len = column->instance ? wcslen( column->instance ) : path->instance_len;
    SIZE_T size = path->machine_len + path->object_len + instance_len + path->parent_len + path->counter_len + 32;
    WCHAR *full, index[16] = L"";
    DWORD nth = column->instance ? column->nth : path->index;

    if (!(full = malloc( size * sizeof(WCHAR) )))
    {
        text->failed = TRUE;
        return;
    }
    if (nth && nth != PERF_NO_UNIQUE_ID) _snwprintf( index, ARRAYSIZE(index), L"#%lu", nth );
    if (!instance)
        _snwprintf( full, size, L"%.*s\\%.*s\\%.*s", (int)path->machine_len, path->machine, (int)path->object_len,
                    path->object, (int)path->counter_len, path->counter );
    else
        _snwprintf( full, size, L"%.*s\\%.*s(%.*s%s%.*s%s)\\%.*s", (int)path->machine_len, path->machine,
                    (int)path->object_len, path->object, column->instance ? 0 : (int)path->parent_len,
                    path->parent ? path->parent : L"", !column->instance && path->parent ? L"/" : L"",
                    (int)instance_len, instance, index, (int)path->counter_len, path->counter );
    append_fieldW( text, delimiter, full );
    free( full );
}

static PDH_STATUS write_text( struct log *log, const struct text *text )
{
    LARGE_INTEGER size, zero = { { 0 } };
    DWORD written;

    if (text->failed) return PDH_MEMORY_ALLOCATION_FAILURE;
    if (!SetFilePointerEx( log->file, zero, &size, FILE_END )) return GetLastError();
    if (log->max_size && size.QuadPart + text->used > log->max_size) return PDH_LOG_FILE_TOO_SMALL;
    if (!WriteFile( log->file, text->data, text->used, &written, NULL )) return GetLastError();
    return written == text->used ? ERROR_SUCCESS : ERROR_DISK_FULL;
}

static PDH_STATUS write_header( struct log *log )
{
    PDH_FMT_COUNTERVALUE_ITEM_W *items;
    TIME_ZONE_INFORMATION zone;
    struct counter *counter;
    struct text text = { 0 };
    WCHAR title[128];
    PDH_STATUS ret = ERROR_SUCCESS;
    DWORD id, count, i, fields;
    BOOL daylight, added = TRUE;
    SIZE_T first;

    LIST_FOR_EACH_ENTRY( counter, &log->query->counters, struct counter, entry )
    {
        if (counter->every_counter) continue;
        if (!counter->wildcard)
        {
            added = added && add_column( log, counter, NULL, 0 );
            continue;
        }
        items = get_instances( counter, &count );
        for (i = 0; i < count; i++)
            added = added && add_column( log, counter, items[i].szName, count_name( items, i, items[i].szName ) );
        free( items );
    }
    if (!added) return PDH_MEMORY_ALLOCATION_FAILURE;

    id = GetTimeZoneInformation( &zone );
    daylight = id == TIME_ZONE_ID_DAYLIGHT;
    _snwprintf( title, ARRAYSIZE(title), L"(PDH-%s 4.0) (%s)(%ld)", log->type == PDH_LOG_TYPE_TSV ? L"TSV" : L"CSV",
                daylight ? zone.DaylightName : zone.StandardName,
                zone.Bias + (daylight ? zone.DaylightBias : id == TIME_ZONE_ID_STANDARD ? zone.StandardBias : 0) );
    title[ARRAYSIZE(title) - 1] = 0;
    append_fieldW( &text, 0, title );
    first = text.used;
    for (fields = 0; fields < log->column_count; fields++)
        append_path( &text, log->delimiter, log->columns[fields].counter, &log->columns[fields] );
    if (log->user_strings) append_field( &text, log->delimiter, log->caption ? log->caption : "" );

    if (!log->old_header)
    {
        append( &text, "\r\n", 2 );
        ret = write_text( log, &text );
    }
    else if (text.failed)
        ret = PDH_MEMORY_ALLOCATION_FAILURE;
    else if (text.used - first != strlen( log->old_header ) ||
             memcmp( text.data + first, log->old_header, text.used - first ))
        ret = PDH_LOG_FILE_OPEN_ERROR;
    free( text.data );
    log->header_done = !ret;
    if (ret)
    {
        for (i = 0; i < log->column_count; i++)
        {
            free( log->columns[i].path );
            free( log->columns[i].instance );
        }
        log->column_count = 0;
    }
    return ret;
}

static BOOL get_column_value( const struct log *log, const struct column *column, double *value )
{
    PDH_FMT_COUNTERVALUE_ITEM_W *items;
    PDH_FMT_COUNTERVALUE formatted;
    struct counter *counter;
    DWORD count, i, nth = 0;
    BOOL found = FALSE;

    LIST_FOR_EACH_ENTRY( counter, &log->query->counters, struct counter, entry )
    {
        if (counter != column->counter || wcscmp( counter->path, column->path )) continue;
        found = TRUE;
        break;
    }
    if (!found) return FALSE;
    if (!column->instance)
    {
        if (PdhGetFormattedCounterValue( counter, PDH_FMT_DOUBLE, NULL, &formatted )) return FALSE;
        *value = formatted.doubleValue;
        return formatted.CStatus == PDH_CSTATUS_VALID_DATA || formatted.CStatus == PDH_CSTATUS_NEW_DATA;
    }

    found = FALSE;
    items = get_instances( counter, &count );
    for (i = 0; i < count; i++)
    {
        if (wcscmp( items[i].szName, column->instance ) || nth++ != column->nth) continue;
        found = items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA ||
                items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA;
        *value = items[i].FmtValue.doubleValue;
        break;
    }
    free( items );
    return found;
}

static PDH_STATUS write_record( struct log *log, const char *user_string )
{
    struct counter *first;
    struct text text = { 0 };
    SYSTEMTIME time;
    char buffer[64];
    PDH_STATUS ret;
    double value;
    DWORD i;

    if (!log->query) return PDH_INVALID_HANDLE;
    if ((ret = PdhCollectQueryData( log->query ))) return ret;
    if (!log->header_done && (ret = write_header( log ))) return ret;

    first = LIST_ENTRY( list_head( &log->query->counters ), struct counter, entry );
    if (!FileTimeToSystemTime( &first->stamp, &time )) return GetLastError();
    _snprintf( buffer, sizeof(buffer), "%02u/%02u/%04u %02u:%02u:%02u.%03u", time.wMonth, time.wDay, time.wYear,
               time.wHour, time.wMinute, time.wSecond, time.wMilliseconds );
    append_field( &text, 0, buffer );
    for (i = 0; i < log->column_count; i++)
    {
        if (get_column_value( log, &log->columns[i], &value )) _snprintf( buffer, sizeof(buffer), "%.17g", value );
        else strcpy( buffer, " " );
        append_field( &text, log->delimiter, buffer );
    }
    if (log->user_strings) append_field( &text, log->delimiter, user_string ? user_string : "" );
    append( &text, "\r\n", 2 );
    ret = write_text( log, &text );
    free( text.data );
    return ret;
}

/***********************************************************************
 *              PdhUpdateLogA   (PDH.@)
 */
PDH_STATUS WINAPI PdhUpdateLogA( PDH_HLOG handle, LPCSTR user_string )
{
    struct log *log;
    PDH_STATUS ret;

    TRACE( "%p %s\n", handle, debugstr_a(user_string) );

    if (user_string && !*user_string) return PDH_INVALID_ARGUMENT;
    EnterCriticalSection( &pdh_handle_cs );
    log = find_log( handle );
    ret = log && log->writing ? write_record( log, user_string ) : PDH_INVALID_HANDLE;
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}

/***********************************************************************
 *              PdhUpdateLogW   (PDH.@)
 */
PDH_STATUS WINAPI PdhUpdateLogW( PDH_HLOG handle, LPCWSTR user_string )
{
    char *user_stringA = NULL;
    PDH_STATUS ret;

    if (user_string && !(user_stringA = strdup_wa( user_string ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    ret = PdhUpdateLogA( handle, user_stringA );
    free( user_stringA );
    return ret;
}

/***********************************************************************
 *              PdhCloseLog   (PDH.@)
 */
PDH_STATUS WINAPI PdhCloseLog( PDH_HLOG handle, DWORD flags )
{
    struct query *query;
    struct log *log;

    TRACE( "%p %#lx\n", handle, flags );

    if (handle == H_REALTIME_DATASOURCE) return ERROR_SUCCESS;
    EnterCriticalSection( &pdh_handle_cs );
    if (!(log = find_log( handle )))
    {
        LeaveCriticalSection( &pdh_handle_cs );
        return PDH_INVALID_HANDLE;
    }
    query = log->query;
    if (query && !log->header_done && !log->old_header) write_header( log );
    list_remove( &log->entry );
    log_release( log );
    LeaveCriticalSection( &pdh_handle_cs );

    if (query && (flags & PDH_FLAGS_CLOSE_QUERY)) return PdhCloseQuery( query );
    return ERROR_SUCCESS;
}

/* caller must hold pdh_handle_cs */
void log_forget_query( const struct query *query )
{
    struct log *log;

    LIST_FOR_EACH_ENTRY( log, &open_logs, struct log, entry )
        if (log->query == query) log->query = NULL;
}

/***********************************************************************
 *              PdhGetLogFileSize   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetLogFileSize( PDH_HLOG handle, LONGLONG *size )
{
    PDH_STATUS ret = ERROR_SUCCESS;
    LARGE_INTEGER length;
    struct log *log;

    TRACE( "%p %p\n", handle, size );

    if (!size) return PDH_INVALID_ARGUMENT;
    EnterCriticalSection( &pdh_handle_cs );
    if (!(log = find_log( handle ))) ret = PDH_INVALID_HANDLE;
    else if (!GetFileSizeEx( log->file, &length )) ret = PDH_LOG_FILE_OPEN_ERROR;
    else *size = length.QuadPart;
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}

/***********************************************************************
 *              PdhGetLogFileTypeW   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetLogFileTypeW( LPCWSTR name, LPDWORD type )
{
    char buffer[16];
    HANDLE file;
    DWORD read;

    TRACE( "%s %p\n", debugstr_w(name), type );

    if (!name || !type) return PDH_INVALID_ARGUMENT;
    file = CreateFileW( name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, NULL );
    if (file == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ?
               PDH_FILE_NOT_FOUND : PDH_LOG_FILE_OPEN_ERROR;
    if (!ReadFile( file, buffer, sizeof(buffer), &read, NULL )) read = 0;
    CloseHandle( file );
    *type = log_type_from_header( buffer, read );
    return *type ? ERROR_SUCCESS : PDH_UNKNOWN_LOG_FORMAT;
}

/***********************************************************************
 *              PdhGetLogFileTypeA   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetLogFileTypeA( LPCSTR name, LPDWORD type )
{
    WCHAR *nameW;
    PDH_STATUS ret;

    if (!name) return PDH_INVALID_ARGUMENT;
    if (!(nameW = strdup_aw( name ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    ret = PdhGetLogFileTypeW( nameW, type );
    free( nameW );
    return ret;
}

/***********************************************************************
 *              PdhUpdateLogFileCatalog   (PDH.@)
 */
PDH_STATUS WINAPI PdhUpdateLogFileCatalog( PDH_HLOG handle )
{
    PDH_STATUS ret;

    TRACE( "%p\n", handle );

    /* text logs have no catalog */
    EnterCriticalSection( &pdh_handle_cs );
    ret = find_log( handle ) ? PDH_NOT_IMPLEMENTED : PDH_INVALID_HANDLE;
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}

static PDH_STATUS get_time_range( const struct log *log, DWORD *entries, PDH_TIME_INFO *info, DWORD *size )
{
    if (!log->record_count)
    {
        *entries = 0;
        return PDH_NO_DATA;
    }
    info->StartTime = log->records[0].time;
    info->EndTime = log->records[log->record_count - 1].time;
    info->SampleCount = log->record_count;
    *entries = 1;
    *size = sizeof(*info);
    return ERROR_SUCCESS;
}

/***********************************************************************
 *              PdhGetDataSourceTimeRangeH   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetDataSourceTimeRangeH( PDH_HLOG handle, LPDWORD entries, PPDH_TIME_INFO info, LPDWORD size )
{
    struct log *log;
    PDH_STATUS ret;

    TRACE( "%p %p %p %p\n", handle, entries, info, size );

    if (!entries || !info || !size || *size < sizeof(*info)) return PDH_INVALID_ARGUMENT;
    if (handle == H_REALTIME_DATASOURCE) return PDH_DATA_SOURCE_IS_REAL_TIME;
    EnterCriticalSection( &pdh_handle_cs );
    log = find_log( handle );
    ret = log && !log->writing ? get_time_range( log, entries, info, size ) : PDH_INVALID_HANDLE;
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}

/***********************************************************************
 *              PdhGetDataSourceTimeRangeW   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetDataSourceTimeRangeW( LPCWSTR source, LPDWORD entries, PPDH_TIME_INFO info, LPDWORD size )
{
    struct log *log;
    PDH_STATUS ret;

    TRACE( "%s %p %p %p\n", debugstr_w(source), entries, info, size );

    if (!entries || !info || !size || *size < sizeof(*info)) return PDH_INVALID_ARGUMENT;
    if (!source || !*source) return PDH_DATA_SOURCE_IS_REAL_TIME;
    if ((ret = log_open_file( source, &log ))) return ret;
    ret = get_time_range( log, entries, info, size );
    log_release( log );
    return ret;
}

/***********************************************************************
 *              PdhGetDataSourceTimeRangeA   (PDH.@)
 */
PDH_STATUS WINAPI PdhGetDataSourceTimeRangeA( LPCSTR source, LPDWORD entries, PPDH_TIME_INFO info, LPDWORD size )
{
    WCHAR *sourceW = NULL;
    PDH_STATUS ret;

    if (source && !(sourceW = strdup_aw( source ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    ret = PdhGetDataSourceTimeRangeW( sourceW, entries, info, size );
    free( sourceW );
    return ret;
}

/***********************************************************************
 *              PdhReadRawLogRecord   (PDH.@)
 */
PDH_STATUS WINAPI PdhReadRawLogRecord( PDH_HLOG handle, FILETIME stamp, PPDH_RAW_LOG_RECORD record, LPDWORD size )
{
    LONGLONG time = ((LONGLONG)stamp.dwHighDateTime << 32) | stamp.dwLowDateTime;
    PDH_STATUS ret = ERROR_SUCCESS;
    const struct record *found = NULL;
    struct log *log;
    DWORD needed, i;

    TRACE( "%p %I64x %p %p\n", handle, time, record, size );

    if (!size || (!record && *size)) return PDH_INVALID_ARGUMENT;
    EnterCriticalSection( &pdh_handle_cs );
    if (!(log = find_log( handle )) || log->writing)
    {
        LeaveCriticalSection( &pdh_handle_cs );
        return PDH_INVALID_HANDLE;
    }
    for (i = 0; i < log->record_count && log->records[i].time <= time; i++) found = &log->records[i];
    if (!found)
        ret = PDH_ENTRY_NOT_IN_LOG_FILE;
    else
    {
        needed = FIELD_OFFSET( PDH_RAW_LOG_RECORD, RawBytes ) + found->len + 1;
        if (*size < needed)
            ret = PDH_MORE_DATA;
        else
        {
            record->dwStructureSize = needed;
            record->dwRecordType = log->type;
            record->dwItems = found->len + 1;
            memcpy( record->RawBytes, found->text, found->len );
            record->RawBytes[found->len] = 0;
        }
        *size = needed;
    }
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}

/***********************************************************************
 *              PdhBindInputDataSourceW   (PDH.@)
 */
PDH_STATUS WINAPI PdhBindInputDataSourceW( PDH_HLOG *source, LPCWSTR names )
{
    TRACE( "%p %s\n", source, debugstr_w(names) );

    if (!source) return PDH_INVALID_ARGUMENT;
    *source = H_REALTIME_DATASOURCE;
    if (!names || !*names) return ERROR_SUCCESS;
    /* only binary logs can be bound together */
    if (names[wcslen( names ) + 1]) return PDH_INVALID_ARGUMENT;
    return open_log_for_reading( names, source );
}

/***********************************************************************
 *              PdhBindInputDataSourceA   (PDH.@)
 */
PDH_STATUS WINAPI PdhBindInputDataSourceA( PDH_HLOG *source, LPCSTR names )
{
    WCHAR *namesW;
    const char *end;
    PDH_STATUS ret;
    int len;

    if (!names || !*names) return PdhBindInputDataSourceW( source, NULL );
    for (end = names; *end; end += strlen( end ) + 1) ;
    len = MultiByteToWideChar( CP_ACP, 0, names, end - names + 1, NULL, 0 );
    if (!(namesW = malloc( len * sizeof(WCHAR) ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    MultiByteToWideChar( CP_ACP, 0, names, end - names + 1, namesW, len );
    ret = PdhBindInputDataSourceW( source, namesW );
    free( namesW );
    return ret;
}

/* a path without a machine applies to the counters of every machine */
static const WCHAR *comparable_path( const WCHAR *column, const WCHAR *path )
{
    const WCHAR *object;

    if ((path[0] == '\\' && path[1] == '\\') || column[0] != '\\' || column[1] != '\\') return column;
    object = wcschr( column + 2, '\\' );
    return object ? object : column;
}

static DWORD find_field( const struct log *log, const WCHAR *path )
{
    DWORD i;

    for (i = 0; i < log->field_count; i++)
        if (log->paths[i] && !_wcsicmp( comparable_path( log->paths[i], path ), path )) return i;
    return FIELD_NONE;
}

PDH_STATUS log_validate_path( const struct log *log, const WCHAR *path )
{
    if (!path || !*path) return PDH_INVALID_ARGUMENT;
    return find_field( log, path ) == FIELD_NONE ? PDH_CSTATUS_NO_COUNTER : ERROR_SUCCESS;
}

PDH_STATUS log_expand_path( const struct log *log, const WCHAR *path, WCHAR **result, SIZE_T *result_len )
{
    SIZE_T len = 1;
    WCHAR *out;
    DWORD i, pass;

    *result = out = NULL;
    *result_len = 0;
    for (pass = 0; pass < 2; pass++)
    {
        for (i = 0; i < log->field_count; i++)
        {
            if (!log->paths[i] || !PerfMatchWildcard( path, wcslen( path ), comparable_path( log->paths[i], path ) ))
                continue;
            if (!pass) len += wcslen( log->paths[i] ) + 1;
            else
            {
                wcscpy( out, log->paths[i] );
                out += wcslen( out ) + 1;
            }
        }
        if (pass) break;
        if (len == 1) return ERROR_SUCCESS;
        if (!(*result = out = malloc( len * sizeof(WCHAR) ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    }
    *out = 0;
    *result_len = len;
    return ERROR_SUCCESS;
}

PDH_STATUS log_open_counter( const struct log *log, struct counter *counter, const WCHAR *path )
{
    DWORD field;

    if (wcschr( path, '*' ))
    {
        FIXME( "wildcards are not supported for logs: %s\n", debugstr_w(path) );
        return PDH_NOT_IMPLEMENTED;
    }
    if ((field = find_field( log, path )) == FIELD_NONE) return PDH_CSTATUS_NO_COUNTER;
    if (!(counter->path = _wcsdup( log->paths[field] ))) return PDH_MEMORY_ALLOCATION_FAILURE;
    counter->log_field = field;
    counter->type = PERF_COUNTER_LARGE_RAWCOUNT;
    counter->status = PDH_CSTATUS_INVALID_DATA;
    return parse_counter_path( counter->path, &counter->parsed );
}

static void read_counter( const struct log *log, const struct record *record, DWORD fields, struct counter *counter )
{
    DWORD offset, len;
    char *text, *end;
    double value;

    PerfFreeSamples( &counter->previous );
    counter->previous = counter->samples;
    memset( &counter->samples, 0, sizeof(counter->samples) );
    counter->collected = TRUE;
    counter->status = PDH_CSTATUS_INVALID_DATA;
    counter->stamp.dwLowDateTime = (DWORD)record->time;
    counter->stamp.dwHighDateTime = (DWORD)(record->time >> 32);

    if (counter->log_field >= fields) return;
    offset = log->offsets[counter->log_field];
    len = field_length( record->text + offset, record->len - offset, log->delimiter );
    if (!(text = copy_field( record->text + offset, len ))) return;
    value = strtod( text, &end );
    if (end != text && value > -9.2e18 && value < 9.2e18 && (counter->samples.Items = calloc( 1, sizeof(PERF_SAMPLE) )))
    {
        counter->samples.Count = 1;
        counter->samples.Items[0].First = (LONGLONG)value;
        counter->log_value = value;
        counter->status = ERROR_SUCCESS;
    }
    free( text );
}

PDH_STATUS log_collect( struct query *query )
{
    struct log *log = query->log;
    const struct record *record;
    struct counter *counter;
    DWORD pos, field;

    while (query->log_position < log->record_count && log->records[query->log_position].time < query->log_start)
        query->log_position++;
    if (query->log_position >= log->record_count || log->records[query->log_position].time > query->log_end)
        return PDH_NO_MORE_DATA;

    record = &log->records[query->log_position++];
    for (pos = field = 0; field < log->field_count && pos <= record->len; field++)
    {
        log->offsets[field] = pos;
        pos += field_length( record->text + pos, record->len - pos, log->delimiter ) + 1;
    }
    LIST_FOR_EACH_ENTRY( counter, &query->counters, struct counter, entry )
        read_counter( log, record, field, counter );
    return ERROR_SUCCESS;
}

/***********************************************************************
 *              PdhSetQueryTimeRange   (PDH.@)
 */
PDH_STATUS WINAPI PdhSetQueryTimeRange( PDH_HQUERY handle, PPDH_TIME_INFO info )
{
    struct query *query = handle;
    PDH_STATUS ret = ERROR_SUCCESS;

    TRACE( "%p %p\n", handle, info );

    if (!info) return PDH_INVALID_ARGUMENT;
    EnterCriticalSection( &pdh_handle_cs );
    if (!query || query->magic != PDH_MAGIC_QUERY || !query->log)
        ret = PDH_INVALID_HANDLE;
    else if (info->EndTime <= info->StartTime)
        ret = PDH_INVALID_ARGUMENT;
    else
    {
        query->log_start = info->StartTime;
        query->log_end = info->EndTime;
        query->log_position = 0;
    }
    LeaveCriticalSection( &pdh_handle_cs );
    return ret;
}
