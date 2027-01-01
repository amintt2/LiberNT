/*
 * PROJECT:     LiberNT search library
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     A path may be shown only if every name on it may be seen in its own folder
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include <libernt/search.h>

#define SEEN_COUNT (sizeof(((SEARCH_SEEN *)0)->Folders) / sizeof(((SEARCH_SEEN *)0)->Folders[0]))

static int
IsFolderListed(SEARCH_SEEN *Seen, uint64_t Parent, uint64_t Folder, const wchar_t *Name, size_t Length,
               SEARCH_IS_LISTED *IsListed, void *Context)
{
    size_t i;

    for (i = 0; i < Seen->Count; i++)
    {
        if (Seen->Folders[i].Folder == Folder && Seen->Folders[i].Parent == Parent)
            return Seen->Folders[i].Listed;
    }
    i = Seen->Next;
    Seen->Folders[i].Parent = Parent;
    Seen->Folders[i].Folder = Folder;
    Seen->Folders[i].Listed = IsListed(Context, Parent, Name, Length);
    Seen->Next = (i + 1) % SEEN_COUNT;
    if (Seen->Count < SEEN_COUNT)
        Seen->Count++;
    return Seen->Folders[i].Listed;
}

int
SearchMaySee(const wchar_t *Path, const uint64_t *Folders, size_t Count, SEARCH_SEEN *Seen, SEARCH_IS_LISTED *IsListed, void *Context)
{
    size_t Length, i;

    for (i = 0; i < Count; i++)
    {
        if (*Path++ != L'\\')
            return 0;
        for (Length = 0; Path[Length] && Path[Length] != L'\\'; Length++)
            ;
        if (!Length)
            return 0;
        if (i == Count - 1)
            return !Path[Length] && IsListed(Context, Folders[i], Path, Length);
        if (!IsFolderListed(Seen, Folders[i], Folders[i + 1], Path, Length, IsListed, Context))
            return 0;
        Path += Length;
    }
    return 0;
}
