/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Change the tag table of ICC profiles and read named colors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"

#include "tags.h"

#define TABLE_START 128
#define ENTRY_SIZE 12
#define MAX_PROFILE_SIZE 0x7fffff00
#define MAX_TAGS 1024

#define NAMED_COLOR2_TYPE 0x6e636c32 /* 'ncl2' */
#define NAMED_COLOR2_HEADER 84
#define NAME_SIZE 32

struct tag
{
    unsigned int signature;
    unsigned int offset; /* in the old file, 0 for new data */
    unsigned int old_size;
    unsigned int size;
    unsigned int new_offset;
    unsigned int source; /* index of the tag that has the same data, or the own index */
};

static unsigned int get32( const unsigned char *p )
{
    return (unsigned int)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3];
}

static void set32( unsigned char *p, unsigned int value )
{
    p[0] = value >> 24;
    p[1] = value >> 16;
    p[2] = value >> 8;
    p[3] = value;
}

/* Reads the table with room for one more tag. */
static struct tag *read_table( const unsigned char *data, unsigned int size, unsigned int *count )
{
    struct tag *tags;
    unsigned int i, j;

    if (size < TABLE_START + 4) return NULL;
    *count = get32( data + TABLE_START );
    if (*count > (size - TABLE_START - 4) / ENTRY_SIZE || *count > MAX_TAGS) return NULL;
    if (!(tags = calloc( *count + 1, sizeof(*tags) ))) return NULL;

    for (i = 0; i < *count; i++)
    {
        const unsigned char *entry = data + TABLE_START + 4 + ENTRY_SIZE * i;

        tags[i].signature = get32( entry );
        tags[i].offset = get32( entry + 4 );
        tags[i].size = tags[i].old_size = get32( entry + 8 );
        if (tags[i].offset > size || tags[i].size > size - tags[i].offset)
        {
            free( tags );
            return NULL;
        }
        for (j = 0; j < i; j++)
            if (tags[j].offset == tags[i].offset && tags[j].size == tags[i].size) break;
        tags[i].source = j;
    }
    return tags;
}

static unsigned int find_tag( const struct tag *tags, unsigned int count, unsigned int signature )
{
    unsigned int i;

    for (i = 0; i < count && tags[i].signature != signature; i++) ;
    return i;
}

/* The tag no longer has its data in common with others. */
static void separate_tag( struct tag *tags, unsigned int count, unsigned int index )
{
    unsigned int i, heir = count;

    for (i = 0; i < count; i++)
    {
        if (i == index || tags[i].source != index) continue;
        if (heir == count) heir = i;
        tags[i].source = heir;
    }
    tags[index].source = index;
}

static unsigned int write_table( unsigned char **data, unsigned int *size, struct tag *tags, unsigned int count )
{
    unsigned long long total = TABLE_START + 4 + (unsigned long long)ENTRY_SIZE * count;
    unsigned char *file;
    unsigned int i;

    for (i = 0; i < count; i++)
    {
        if (tags[i].source != i) continue;
        tags[i].new_offset = (unsigned int)total;
        total += ((unsigned long long)tags[i].size + 3) & ~3ull;
        if (total > MAX_PROFILE_SIZE) return ERROR_NOT_ENOUGH_MEMORY;
    }
    if (!(file = calloc( 1, total ))) return ERROR_NOT_ENOUGH_MEMORY;

    memcpy( file, *data, TABLE_START );
    set32( file, (unsigned int)total );
    set32( file + TABLE_START, count );
    for (i = 0; i < count; i++)
    {
        unsigned char *entry = file + TABLE_START + 4 + ENTRY_SIZE * i;
        const struct tag *source = &tags[tags[i].source];

        set32( entry, tags[i].signature );
        set32( entry + 4, source->new_offset );
        set32( entry + 8, source->size );
        if (tags[i].source == i && tags[i].offset)
            memcpy( file + tags[i].new_offset, *data + tags[i].offset,
                    tags[i].size < tags[i].old_size ? tags[i].size : tags[i].old_size );
    }
    free( *data );
    *data = file;
    *size = (unsigned int)total;
    return ERROR_SUCCESS;
}

unsigned int resize_tag( unsigned char **data, unsigned int *size, unsigned int tag, unsigned int tag_size )
{
    unsigned int count, index, i, error;
    struct tag *tags = read_table( *data, *size, &count );

    if (!tags) return ERROR_INVALID_PROFILE;
    index = find_tag( tags, count, tag );
    if (index == count)
    {
        if (!tag_size)
        {
            free( tags );
            return ERROR_TAG_NOT_FOUND;
        }
        tags[index].signature = tag;
        tags[index].source = index;
        count++;
    }
    else
        separate_tag( tags, count, index );
    tags[index].size = tag_size;

    if (!tag_size)
    {
        memmove( tags + index, tags + index + 1, (count - index - 1) * sizeof(*tags) );
        count--;
        for (i = 0; i < count; i++)
            if (tags[i].source > index) tags[i].source--;
    }
    error = write_table( data, size, tags, count );
    free( tags );
    return error;
}

unsigned int reference_tag( unsigned char **data, unsigned int *size, unsigned int tag, unsigned int source )
{
    unsigned int count, index, error;
    struct tag *tags = read_table( *data, *size, &count );

    if (!tags) return ERROR_INVALID_PROFILE;
    index = find_tag( tags, count, source );
    if (find_tag( tags, count, tag ) != count)
        error = ERROR_DUPLICATE_TAG;
    else if (index == count)
        error = ERROR_TAG_NOT_FOUND;
    else
    {
        tags[count].signature = tag;
        tags[count].source = tags[index].source;
        error = write_table( data, size, tags, count + 1 );
    }
    free( tags );
    return error;
}

int open_named_colors( const unsigned char *tag, unsigned int size, struct named_colors *colors )
{
    if (size < NAMED_COLOR2_HEADER || get32( tag ) != NAMED_COLOR2_TYPE) return 0;
    colors->flags = get32( tag + 8 );
    colors->count = get32( tag + 12 );
    colors->coordinates = get32( tag + 16 );
    colors->prefix = tag + 20;
    colors->suffix = tag + 20 + NAME_SIZE;
    colors->entries = tag + NAMED_COLOR2_HEADER;
    if (colors->coordinates > 15) return 0;
    colors->entry_size = NAME_SIZE + 2 * (3 + colors->coordinates);
    return colors->count <= (size - NAMED_COLOR2_HEADER) / colors->entry_size;
}

unsigned int find_named_color( const struct named_colors *colors, const char *name )
{
    unsigned int i;

    for (i = 0; i < colors->count; i++)
        if (!strncmp( (const char *)colors->entries + (size_t)colors->entry_size * i, name, NAME_SIZE )) return i + 1;
    return 0;
}

int get_named_color( const struct named_colors *colors, unsigned int index, char *name )
{
    if (!index || index > colors->count) return 0;
    memcpy( name, colors->entries + (size_t)colors->entry_size * (index - 1), NAME_SIZE );
    name[NAME_SIZE - 1] = 0;
    return 1;
}
