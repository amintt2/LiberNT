/*
 * PROJECT:     LiberNT host-native tests
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     The FAT volume of the RAM disk is labelled with the visible product name
 * COPYRIGHT:   Copyright 2026 LiberNT
 */

#include "../../../bootloader/ramdisk/fatformat.c"

#undef printf
int printf(const char *, ...);

static int Check(PCSTR Name, PCSTR Expected)
{
    CHAR Label[12] = "...........";

    SetFatLabel(Label, 11, Name);
    if (!strcmp(Label, Expected))
        return 0;
    printf("%s became '%s', expected '%s'\n", Name, Label, Expected);
    return 1;
}

int main(void)
{
    static UCHAR Expected[sizeof(((PFAT32_BOOTSECTOR)0)->VolumeLabel)];
    static UCHAR Volume[36 * 1024 * 1024];
    PFAT32_BOOTSECTOR BootSector = (PFAT32_BOOTSECTOR)Volume;
    RAMDISK_FAT32_LAYOUT Layout;
    int Failures = Check("LiberNT", "LIBERNT    ");

    Failures += Check("OpenEleven", "OPENELEVEN ");
    Failures += Check("Another Name", "ANOTHER NAM");
    if (!FormatFat32Volume(Volume, sizeof(Volume), 0, &Layout))
    {
        printf("the volume was not formatted\n");
        return 1;
    }
    SetFatLabel((PCHAR)Expected, sizeof(Expected), LIBERNT_BRAND_NAME);
    if (memcmp(BootSector->VolumeLabel, Expected, sizeof(Expected)))
    {
        printf("the volume is labelled '%.11s'\n", (char *)BootSector->VolumeLabel);
        Failures++;
    }
    return Failures != 0;
}
