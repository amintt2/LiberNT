/*
 * PROJECT:     LiberNT color management
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Change the tag table of ICC profiles and read named colors
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#ifndef _MSCMS_TAGS_H_
#define _MSCMS_TAGS_H_

/* The functions return ERROR_SUCCESS or an error. They replace *data, which comes from malloc. */
unsigned int resize_tag( unsigned char **data, unsigned int *size, unsigned int tag, unsigned int tag_size );
unsigned int reference_tag( unsigned char **data, unsigned int *size, unsigned int tag, unsigned int source );

struct named_colors
{
    unsigned int flags;
    unsigned int count;
    unsigned int coordinates;
    unsigned int entry_size;
    const unsigned char *prefix;
    const unsigned char *suffix;
    const unsigned char *entries;
};

int open_named_colors( const unsigned char *tag, unsigned int size, struct named_colors *colors );
/* The names have 32 bytes. Indexes count from 1, 0 means not found. */
unsigned int find_named_color( const struct named_colors *colors, const char *name );
int get_named_color( const struct named_colors *colors, unsigned int index, char *name );

#endif /* _MSCMS_TAGS_H_ */
