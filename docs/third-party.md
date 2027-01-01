# Third-party parts of the image

Every program, library, font, picture, sound, firmware and driver of other authors that LiberNT builds or ships, with its licence and what the licence asks for.

This page is written by `sdk/tools/third_party.py page` from `media/doc/third-party.json`. Change that file, not this page.

## Rules

- A new feed, a new `3rdparty` folder, and a new font, picture, sound, firmware, binary or licence file needs an entry in `media/doc/third-party.json`. The host test `licences.inventory` fails without it, because a part nobody wrote down ships without its notice.
- `texts` names licence files, `comments` names source files whose copyright comments are the notice. The build gathers both into `%SystemRoot%\System32\licenses\third-party.txt`. `installed` names a notice that another CMake file installs.
- `source` says whether the licence asks for the source and where it is. `here` means the public LiberNT commit of the release holds it. `archive` means the file was built elsewhere: the field `archive` names its sources in `media/doc/third-party-sources.json`, and `sdk/tools/source_archive.py pack` puts them into the source archive of the release.
- `status` is `blocked` when the part may not be given to others, and `unclear` when nobody can show that it may. Both need a note, and both must be settled before a release.
- Write "not recorded" when the origin or the version is unknown. Do not guess.

Paths of notices are below `%SystemRoot%`. `third-party.txt` is in `System32\licenses`.

## May not be redistributed

An image with these parts must not be given to others.

| Part | Path | In the image | Why |
| --- | --- | --- | --- |
| LiberNT logo, mark and banner | `media/graphics/branding`, `bootloader/gui/assets/logo.rgba` | yes | Allowed in an unchanged official build only. A changed build that is given to others needs another name and logo, or written permission. |
| MediaTek netr28ux Wi-Fi driver and firmware | `drivers/network/dd/netr28ux` | amd64 only | A finished Windows driver of MediaTek with its firmware. No licence came with it, and the terms of the Update Catalog do not allow passing it on. |
| Wallpapers from Magnific (Freepik) | `modules/wallpapers/Calm Lake.jpg`, `modules/wallpapers/Feather Droplets.jpg`, `modules/wallpapers/Forest Canopy.jpg`, `modules/wallpapers/Lake Mountains.jpg`, `modules/wallpapers/Lugano Reflections.jpg`, `modules/wallpapers/Modern Villa.jpg`, `modules/wallpapers/Mountain Lake.jpg`, `modules/wallpapers/Night Sky.jpg`, `modules/wallpapers/Oil and Water.jpg`, `modules/wallpapers/Plant Textures.jpg`, `modules/wallpapers/Rain Lights.jpg`, `modules/wallpapers/Sea Bridge.*` | yes | The terms forbid distributing downloaded pictures. Nobody recorded the item, the account or the date of any of them. modules/wallpapers/LICENSE.txt says private builds only. |
| Windows 8 style: pictures from Windows 8.1 | `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_CLOSEBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_MINBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_MAXBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_RESTOREBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_FLYOUTBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_SHOWDESKTOP*.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_TASKBANDBUTTON*.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_CLOSEBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_MINBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_MAXBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_RESTOREBUTTON.bmp` | yes | captionbuttons.py, showdesktop.py and taskbandbutton.py cut these pictures out of Microsoft's file and recolour them, and lightbuttons.py makes the light ones from them. Commits 1c848aa732, 40f596b4bf, f64efac878, c3013413b6 and 6357cc4127 say so. They are in Resources/Themes/Aero/aero.msstyles, the default window style. |

## Rights unclear

Nothing in the repository shows that these parts may be given to others.

| Part | Path | In the image | Why |
| --- | --- | --- | --- |
| Control Panel icons | `media/graphics/control-panel-icons` | yes | 26 pictures taken from a download folder, without author or licence. They are built into the Control Panel applets and shell32.dll. |
| Ellipse and arc routines of App (GraphApp) | `subsystems/win/win32k/gdi/ntgdi/drawing.c` | yes | The licence allows a compiled program to be distributed, but says "You may not sell this software package". The GPL of win32k does not allow such a condition. |
| Explorer toolbar icons | `media/graphics/explorer-toolbar`, `dll/win32/explorerframe/res/toolbar` | yes | Generated pictures. The account and the terms that applied are not recorded. |
| LntGet artwork | `base/applications/cmdutils/lntget/res/lntget.png`, `base/applications/cmdutils/lntget/res/ICON-SOURCE.txt` | no | Not in the image: the program has a Papirus icon now. The picture is still in the public repository. |
| Raspberry Pi 5 test music | `base/applications/cmdutils/rpi5audiotest` | no | No build file uses it, but it is in the public repository without author or licence. |
| Start button pictures | `media/graphics/start-button` | yes | "Supplied" SVG files without author or licence. |
| Wallpaper: Blue Horizon | `modules/wallpapers/BlueHorizon.png` | yes | The default background. It has no author, source or licence on record, and modules/wallpapers/LICENSE.txt does not name it. |
| Wallpaper: Fog Ridge | `modules/wallpapers/Fog Ridge.jpg` | yes | The licence forbids passing photos on through a wallpaper platform. Nobody has confirmed that an operating system with wallpapers is allowed, and the photo page could not be checked. |
| Wallpaper: Sunlit Meadow | `modules/wallpapers/Sunlit Meadow.jpg` | yes | Supplied as a local file without author or licence. |

## Source still missing

The licence of these parts asks for the source, and neither the repository nor the image holds it.

None.

## Sources in the source archive

The files below were built outside this repository. Each source is pinned by its hash or commit.

| Source | For | Origin | How to rebuild | What was compared |
| --- | --- | --- | --- | --- |
| `freefont-src-20120503` | Font: Courier New (FreeMono), Font: FreeSans | https://ftp.gnu.org/gnu/freefont/freefont-src-20120503.tar.gz | BUILDING in the archive: make ttf, with FontForge. The release was made with FontForge of 2012; a later one rounds some outlines differently. | The four FreeSans files are byte for byte those of freefont-ttf-20120503.zip, the release GNU made from this source. |
| `freefont-ttf-20120503` | Font: Courier New (FreeMono) | https://ftp.gnu.org/gnu/freefont/freefont-ttf-20120503.zip | python3 mkcourier.py FOLDER OUTPUT --compare media/fonts makes the Courier New files from the FreeMono files of this archive. | mkcourier.py gives the same characters, widths, names and Arabic forms as the shipped files. At most 125 outlines of a file differ, by 5 units of 1000 or less, because FontForge rounded scaled parts. |
| `wine-symbol` | Font: Symbol and Wingdings | https://github.com/wine-mirror/wine.git, commit c51aee637b7f15853218f719426ba6ff0d275a13 | fontforge -lang=ff -c 'Open($1); Generate($2)' fonts/symbol.sfd symbol.ttf | media/fonts/symbol.ttf is byte for byte fonts/symbol.ttf of this commit. |
| `wine-wingdings` | Font: Symbol and Wingdings | https://github.com/wine-mirror/wine.git, commit 5e3081c82d432b0a4d5e2c13819d82059ef464aa | fontforge -lang=ff -c 'Open($1); Generate($2)' fonts/wingding.sfd wingding.ttf | media/fonts/wingding.ttf is byte for byte fonts/wingding.ttf of this commit. The outlines and widths FontForge 20251009 makes from the SFD file are the same bytes. |
| `wine-courier-raster` | Font: Courier, Fixedsys and System, raster | https://github.com/wine-mirror/wine.git, commit 40166848a7944383a4cfdaac9b18bd03fbb2b4f9 | sfnt2fon -o coure.fon -d 128 fonts/courier.ttf 13,1252,8, with tools/sfnt2fon of the source wine-11.23 | The command gives media/fonts/coure.fon byte for byte. |
| `wine-11.23` | Font: Courier, Fixedsys and System, raster | https://github.com/wine-mirror/wine.git, commit 6a4bd25bb98dd0a840bef4a5ee8e8f4e07f3a987 | sfnt2fon -o vgasys.fon -d 128 fonts/system.ttf 16,1252,7 and sfnt2fon -o vgafix.fon -d 128 fonts/fixedsys.ttf 15,1252,8. tools/sfnt2fon needs FreeType. | The commands give media/fonts/vgasys.fon and media/fonts/vgafix.fon byte for byte. |
| `wine-tahoma` | Font: Tahoma (Bitstream Vera) | https://github.com/wine-mirror/wine.git, commit e2cbfb68ad63e01384826f4d509cd257280b1197 | fontforge -lang=ff -c 'Open($1); Generate($2)' fonts/tahoma.sfd tahoma.ttf. The later changes were made in the TrueType file itself: it is their source, and the history of media/fonts/tahoma.ttf holds each step. | media/fonts/tahoma.ttf of LiberNT commit cd5b304861 is byte for byte fonts/tahoma.ttf of this commit. |
| `wine-tahoma-bold` | Font: Tahoma (Bitstream Vera) | https://github.com/wine-mirror/wine.git, commit d71fb5b54350e3efa0267c362fb6c64e8543db33 | fontforge -lang=ff -c 'Open($1); Generate($2)' fonts/tahomabd.sfd tahomabd.ttf. The later changes were made in the TrueType file itself: it is their source, and the history of media/fonts/tahomabd.ttf holds each step. | media/fonts/tahomabd.ttf of LiberNT commit c2c66aff7d is byte for byte fonts/tahomabd.ttf of this commit. |
| `raspberrypi-device-trees` | Raspberry Pi device trees and overlays | https://github.com/raspberrypi/linux.git, commit 359f37f0faefb712add32a39f98751aea67d5c1f | Build scripts/dtc. For each file: cpp -nostdinc -I scripts/dtc/include-prefixes -undef -D__DTS__ -x assembler-with-cpp NAME.dts \| dtc -@ -I dts -O dtb -b 0 -i FOLDER -o NAME.dtb -. The overlays are arch/arm/boot/dts/overlays/NAME-overlay.dts, with -H epapr and -I include in place of the first -I. | The commands give all 20 device trees and all 356 overlays byte for byte. The files came with raspberrypi/firmware e57538c91b473d23f98bf41fcffdc61b4198a632, whose extra/git_hash names this commit. |
| `u-boot` | U-Boot and OpenSBI for the StarFive JH7110, U-Boot for the Raspberry Pi 3 | https://github.com/u-boot/u-boot.git, commit 0a55b098d6f5f6bafa84fc2f18b433dd167bf729 | Raspberry Pi 3: make rpi_3_32b_defconfig, then make CROSS_COMPILE=arm-linux-gnueabihf- (GCC 12.5.0). StarFive JH7110: copy u-boot-sd.dtsi to arch/riscv/dts/libernt-jh7110-sd-u-boot.dtsi, merge starfive_visionfive2_defconfig and u-boot.config with scripts/kconfig/merge_config.sh, then make CROSS_COMPILE=riscv64-linux-gnu- OPENSBI=fw_dynamic.bin of the source opensbi. | The binaries name this commit. The device tree of the Orange Pi RV made from it has the same content as the shipped one. The binaries themselves were not built again. |
| `opensbi` | U-Boot and OpenSBI for the StarFive JH7110 | https://github.com/riscv-software-src/opensbi.git, commit 6ad246a1494807ee91e36ffcf60e4c30bb309d45 | make PLATFORM=generic CROSS_COMPILE=riscv64-linux-gnu- | Not built again. |
| `spacemit-u-boot` | U-Boot and OpenSBI for the SpacemiT K1 | https://github.com/spacemit-com/uboot-2022.10.git, commit 7f51f4453f9811eeaafbdd839b1bf1b0cc27a413 | FSBL.bin: make k1_defconfig, then make, without the patches. u-boot.itb and the device tree: apply the two patches with git apply, then the same commands. The compiler was GCC 13.3.0 of Buildroot. | Both patches apply to this commit. The device tree of the Orange Pi RV2 made from it has the same content as the shipped one. The binaries themselves were not built again. |
| `spacemit-opensbi` | U-Boot and OpenSBI for the SpacemiT K1 | https://github.com/spacemit-com/opensbi.git, commit fc02b891b17b8bdc1273a39f80aa374cd99ba9a2 | make PLATFORM=generic PLATFORM_DEFCONFIG=k1_defconfig | Not built again. |
| `libime-1.1.10+dict20250327` | libime Pinyin dictionary | https://deb.debian.org/debian/pool/main/libi/libime/libime_1.1.10+dict20250327.orig.tar.xz | DICTIONARY.md, section "Reproduce on a Linux host". | DICTIONARY.md lists the hashes of the inputs and of the result. |

## All parts

| Part | Path | Origin | Version | Licence | In the image | Notice installed | Source offer needed |
| --- | --- | --- | --- | --- | --- | --- | --- |
| AC97 sample driver | `drivers/wdm/audio/drivers/ac97` | https://github.com/microsoftarchive/msdn-code-gallery-microsoft | 411c271 | MIT | yes | yes: `third-party.txt` | no |
| ACPICA | `drivers/bus/acpi/acpica` | https://acpica.org/ | 20260930 | BSD-3-Clause OR GPL-2.0-only | yes | yes: `third-party.txt` | no |
| Adwaita icons | `media/graphics/adwaita-icons`, `media/graphics/user-folders/adwaita`, `*/Adwaita.txt` | https://gitlab.gnome.org/GNOME/adwaita-icon-theme | 82d3057 and 700a078 | LGPL-3.0-only OR CC-BY-SA-3.0 | yes | yes: `third-party.txt` | yes, this repository |
| AMD LibM for Windows | `sdk/lib/crt/math/libm_sse2` | https://github.com/amd/win-libm | 6121d02 | MIT | yes | yes: `third-party.txt` | no |
| Arm optimized string routines | `sdk/lib/crt/string/arm64` | https://github.com/ARM-software/optimized-routines | not recorded | MIT OR Apache-2.0 WITH LLVM-exception | arm64 only | yes: `third-party.txt` | no |
| Asahi Linux interface descriptions | `drivers/wdm/audio/drivers/appleaudio`, `sdk/include/libernt/drivers/appleagxuapi.h`, `sdk/lib/drivers/applertkit/agxinit.c`, `sdk/include/libernt/drivers/appleagxinit.h` | https://github.com/AsahiLinux, https://github.com/aurora-silicon/linux | c880586 | MIT | arm64 only | yes: `third-party.txt` | no |
| Bidirectional text and GIF code in Wine modules | `dll/win32/lpk/bidi.c`, `dll/win32/dwrite/bidi.c`, `dll/win32/windowscodecs/ungif.c`, `dll/win32/msxml3/xpath.c`, `dll/win32/msvcrt/math.c`, `dll/win32/oleaut32/variant.c` | https://www.winehq.org/ | as in Wine | MIT, LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Broadcom and Cypress Wi-Fi firmware | `drivers/network/dd/cyw43455/fw` | https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git | brcmfmac43430 and brcmfmac43455 | Broadcom and Cypress binary redistribution licences | arm64, arm only | yes: `third-party.txt` | no |
| Brotli decoder | `sdk/lib/3rdparty/brotli` | https://github.com/google/brotli | 1.1.0 | MIT | yes | yes: `third-party.txt` | no |
| busybox-w32 | `submodules/busybox-w32`, `base/applications/unixtools` | https://github.com/rmyorston/busybox-w32 | FRP-6354 | GPL-2.0-only | yes | yes: `UnixTools/busybox-LICENSE.txt` | yes, in the image |
| bzip2 | `submodules/bzip2`, `sdk/lib/3rdparty/bzip2` | https://sourceware.org/bzip2/ | 1.0.8 | bzip2-1.0.6 | yes | yes: `system32/licenses/tar.txt` | no |
| C runtime mathematics of Sun, FreeBSD and musl | `sdk/lib/crt/math` | https://www.netlib.org/fdlibm/, https://www.freebsd.org/, https://musl.libc.org/ | not recorded | SunPro, BSD-2-Clause, BSD-3-Clause, MIT | yes | yes: `third-party.txt` | no |
| C-Media CMI8738 driver | `drivers/wdm/audio/drivers/CMIDriver` | https://code.google.com/archive/p/cmediadrivers/ | 1.2.6 | BSD-3-Clause, LGPL-3.0-or-later OR CC-BY-SA-3.0 for one icon | yes | yes: `third-party.txt` | no |
| chmc and lzx_compress | `sdk/tools/hhpcomp` | https://sourceforge.net/projects/chmc/ | not recorded, imported 2015-08-11 | GPL-3.0-or-later | no | not needed | no |
| ClassicOS icons | `media/graphics/user-folders/classicos` | https://github.com/ClassicOS-Themes/ClassicOS-2000-Icons | 6bcd68b781 | BSD-style, media | yes | yes: `third-party.txt` | no |
| Code page tables | `media/nls/src`, `media/nls/LICENSE.icu-data` | https://github.com/unicode-org/icu-data | 6eac2f4d34 | Unicode-3.0 | yes | yes: `third-party.txt` | no |
| Control Panel icons | `media/graphics/control-panel-icons` | not recorded (folder Control-Panel-Icons) | 2026-09-14 | not recorded | yes | **no** | no |
| curl | `submodules/curl`, `base/applications/cmdutils/curl` | https://curl.se/ | 8.24.0 | curl | yes | yes: `system32/licenses/curl.txt` | no |
| DirectX Shader Compiler (dxilconv) | `submodules/dxc`, `sdk/lib/3rdparty/dxc` | https://github.com/microsoft/DirectXShaderCompiler | 1.10.2605.37 | NCSA | yes | yes: `third-party.txt` | no |
| DirectX-Headers and libdxg headers | `sdk/include/psdk/dxcore.h`, `sdk/include/psdk/dxcore_interface.h`, `sdk/include/psdk/d3dukmdt.h`, `sdk/include/psdk/d3dkmdt.h`, `sdk/include/ddk/d3dkmthk.h` | https://github.com/microsoft/DirectX-Headers, https://github.com/microsoft/libdxg | 461ef5138b and 045831e | MIT | yes | yes: `third-party.txt` | no |
| disarm | `ntos/kdbg/arm64` | https://github.com/aengelke/disarm | not recorded | BSD-3-Clause | arm64 only | yes: `third-party.txt` | no |
| dosfstools | `sdk/lib/fslib/vfatlib/check` | https://github.com/dosfstools/dosfstools | 4.1 | GPL-3.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| DXTN texture compression | `dll/3rdparty/dxtn` | http://www.geocities.com/dborca/opengl/tc.html | 1.1 | MIT | yes | yes: `third-party.txt` | no |
| EDK II headers | `sdk/include/libernt/edk2`, `sdk/include/libernt/x86x64` | https://github.com/tianocore/edk2 | not recorded | BSD-2-Clause-Patent | yes | yes: `third-party.txt` | no |
| EDK II network drivers | `media/boot/uefi_drivers/amd64`, `media/boot/uefi_drivers/arm64/HttpDxe.efi`, `media/boot/uefi_drivers/THIRDPARTY_NOTICES.txt`, `media/boot/uefi_drivers/LICENSE.edk2` | https://github.com/tianocore/edk2 | edk2-stable202602 and edk2-stable202605 | BSD-2-Clause-Patent | amd64, arm64 only | yes: `third-party.txt` | no |
| Ellipse and arc routines of App (GraphApp) | `subsystems/win/win32k/gdi/ntgdi/drawing.c` | http://enchantia.com/software/graphapp/, L. Patrick | not recorded | App Software Licence | yes | yes: `third-party.txt` | no |
| Explorer toolbar icons | `media/graphics/explorer-toolbar`, `dll/win32/explorerframe/res/toolbar` | ChatGPT image generator, by the file names | 2026-09-13 | not recorded | yes | **no** | no |
| Farm-Fresh icons | `base/system/winlogon/res/COPYING`, `base/applications/mscutils/eventvwr/res/COPYING` | http://www.fatcow.com/free-icons | not recorded | CC-BY-3.0 | yes | yes: `third-party.txt` | no |
| FatFs | `sdk/lib/3rdparty/fatfs` | http://elm-chan.org/fsw/ff/ | R0.16 with patch 2 | BSD-1-Clause | yes | yes: `third-party.txt` | no |
| FAudio | `sdk/lib/3rdparty/faudio` | https://github.com/FNA-XNA/FAudio | 24.10, from Wine 10.0 | Zlib | yes | yes: `third-party.txt` | no |
| felix86 | `submodules/felix86`, `dll/win32/amd64emu` | https://github.com/OFFTKP/felix86 | 26.10 | MIT, BSD-3-Clause for SoftFloat | riscv64 only | yes: `third-party.txt` | no |
| FEX | `submodules/fex-arm64ec` | https://github.com/LiberNT/FEX | branch main-ros | MIT, BSD-3-Clause for SoftFloat and vixl, BSD-2-Clause for xxHash, BSL-1.0 for range-v3 | arm64 only | yes: `third-party.txt` | no |
| FFmpeg | `submodules/ffmpeg`, `submodules/ffmpeg-payload.cmake` | https://github.com/FFmpeg/FFmpeg | 8.1.3 | LGPL-2.1-or-later | no | not needed | no |
| finger, ftp, telnet and whois of BSD | `base/applications/network/finger`, `base/applications/network/ftp`, `base/applications/network/telnet`, `base/applications/network/whois` | University of California, Berkeley | not recorded | BSD-4-Clause-UC, GPL-2.0-or-later for the rest of telnet | yes | yes: `third-party.txt` | yes, this repository |
| Fluent icon theme | `media/graphics/user-folders/fluent`, `dll/win32/devmgr/resources/Fluent.txt`, `dll/win32/setupapi/res/Icon_Licence/Fluent.txt` | https://github.com/vinceliuice/Fluent-icon-theme | c8a244f571 | GPL-3.0-only | yes | yes: `third-party.txt` | yes, this repository |
| Fluent UI System Icons | `base/applications/capture/res/LICENSE-fluent.txt`, `base/applications/mspaint/res/LICENSE-fluent.txt`, `base/applications/sudoku/res/LICENSE-fluent.txt`, `base/shell/shellframe/res/icons`, `bootloader/gui/assets/LICENSE`, `dll/win32/comdlg32/res/icons/fluent`, `dll/win32/explorerframe/res/sources`, `media/graphics/status-icons`, `media/graphics/tray-icons`, `media/graphics/user-folders/fluentui`, `media/themes/KDE/sources/caption-glyphs`, `media/themes/Win8/win8.msstyles/sources/fluentui-system-icons` | https://github.com/microsoft/fluentui-system-icons | 4d685f77b2 and a3de63245b | MIT | yes | yes: `third-party.txt` | no |
| FluidSynth | `sdk/lib/3rdparty/fluidsynth` | https://www.fluidsynth.org/ | 2.4.2 | LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Font: Arial (Liberation Sans) | `media/fonts/arial*.ttf`, `media/fonts/doc/Arial` | https://github.com/liberationfonts/liberation-fonts | 2.00.1, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Arial Black (Archivo Black) | `media/fonts/ariblk.ttf`, `media/fonts/doc/ArialBlack` | https://github.com/Omnibus-Type/ArchivoBlack | 1.003, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Cascadia Code and Mono | `media/fonts/Cascadia*.ttf`, `media/fonts/doc/Cascadia` | https://github.com/microsoft/cascadia-code | 2407.024 | OFL-1.1 | yes | yes: `3rdParty/Cascadia-OFL.txt` | no |
| Font: Comic Sans MS (Comic Relief) | `media/fonts/comic*.ttf`, `media/fonts/doc/ComicSansMS` | https://github.com/loudifier/Comic-Relief | 1.0, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Courier New (FreeMono) | `media/fonts/cour.ttf`, `media/fonts/courbd.ttf`, `media/fonts/courbi.ttf`, `media/fonts/couri.ttf`, `media/fonts/doc/CourierNew` | http://savannah.gnu.org/projects/freefont/ | 2012-05-03, changed | GPL-3.0-or-later WITH Font-exception-2.0 | yes | yes: `third-party.txt` | yes, the source archive |
| Font: Courier, Fixedsys and System, raster | `media/fonts/coure.fon`, `media/fonts/vgafix.fon`, `media/fonts/vgasys.fon`, `media/fonts/doc/Courier`, `media/fonts/doc/System`, `media/fonts/doc/Fixedsys` | https://www.winehq.org/ | Wine 11.23 | LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, the source archive |
| Font: Franklin Gothic Medium (Libre Franklin) | `media/fonts/framd*.ttf`, `media/fonts/doc/FranklinGothicMedium` | https://github.com/alexeiva/Libre-Franklin | 1.502, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: FreeSans | `media/fonts/FreeSans*.ttf`, `media/fonts/doc/FreeFont` | http://savannah.gnu.org/projects/freefont/ | 2012-05-03 | GPL-3.0-or-later WITH Font-exception-2.0 | yes | yes: `third-party.txt` | yes, the source archive |
| Font: Georgia (Gelasio) | `media/fonts/georgia*.ttf`, `media/fonts/doc/Georgia` | https://github.com/SorkinType/Gelasio | 1.005, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Lucida Console (DejaVu Sans Mono) | `media/fonts/lucon.ttf`, `media/fonts/doc/LucidaConsole` | http://dejavu.sourceforge.net | 2.37, changed | Bitstream-Vera | yes | yes: `third-party.txt` | no |
| Font: Marlett | `media/fonts/Marlett.ttf` | ReactOS, TransGaming Technologies | 0.32 | HPND-style permission, in the name table of the font | yes | not needed: the font file itself carries the copyright and the permission | no |
| Font: Microsoft Sans Serif (Noto) | `media/fonts/micross.ttf`, `media/fonts/doc/MicrosoftSansSerif` | https://fonts.google.com/noto | 4, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: MS Sans Serif, raster | `media/fonts/sserif*.fon`, `media/fonts/ssee*.fon`, `media/fonts/doc/MSSansSerif` | Katayama Hirofumi MZ | 2019-2025 | MIT | yes | yes: `third-party.txt` | no |
| Font: Noto Emoji | `media/fonts/NotoEmoji.ttf`, `media/fonts/Noto-COLRv1.ttf`, `media/fonts/doc/NotoEmoji`, `media/fonts/doc/NotoColorEmoji` | https://github.com/googlefonts/noto-emoji | 3.002 and 2.057 | OFL-1.1 | yes | yes: `3rdParty/NotoEmoji-LICENSE.txt`, `3rdParty/NotoColorEmoji-LICENSE.txt` | no |
| Font: Noto Sans Ethiopic, Myanmar, Tai Le, Tamil, Thaana | `media/fonts/NotoSansEthiopic-Regular.ttf`, `media/fonts/NotoSansMyanmar-Regular.ttf`, `media/fonts/NotoSansTaiLe-Regular.ttf`, `media/fonts/NotoSansTamil-Regular.ttf`, `media/fonts/NotoSansThaana-Regular.ttf`, `media/fonts/doc/NotoSansEthiopic`, `media/fonts/doc/NotoSansMyanmar`, `media/fonts/doc/NotoSansTaiLe`, `media/fonts/doc/NotoSansTamil`, `media/fonts/doc/NotoSansThaana` | https://github.com/notofonts/notofonts.github.io | 2.102, 2.107, 2.002, 2.004, 3.001 | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Noto Sans JP, KR, SC, TC | `media/fonts/NotoSansJP-*.otf`, `media/fonts/NotoSansKR-*.otf`, `media/fonts/NotoSansSC-*.otf`, `media/fonts/NotoSansTC-*.otf`, `media/fonts/doc/NotoSansJP`, `media/fonts/doc/NotoSansKR`, `media/fonts/doc/NotoSansSC`, `media/fonts/doc/NotoSansTC` | https://github.com/notofonts/noto-cjk | 2.004 | OFL-1.1 | yes | yes: `3rdParty/NotoSansJP-LICENSE.txt`, `3rdParty/NotoSansKR-LICENSE.txt`, `3rdParty/NotoSansSC-LICENSE.txt`, `3rdParty/NotoSansTC-LICENSE.txt` | no |
| Font: Noto Sans, Thai, Khmer, Sinhala | `media/fonts/NotoSans-*.ttf`, `media/fonts/NotoSansThai-*.ttf`, `media/fonts/NotoSansKhmer-*.ttf`, `media/fonts/NotoSansSinhala-*.ttf`, `media/fonts/doc/NotoSans`, `media/fonts/doc/NotoSansThai`, `media/fonts/doc/NotoSansKhmer`, `media/fonts/doc/NotoSansSinhala` | https://fonts.google.com/noto | 2.015, 2.002, 2.004, 3.000 | OFL-1.1 | yes | yes: `3rdParty/NotoSans-LICENSE.txt`, `3rdParty/NotoSansThai-LICENSE.txt`, `3rdParty/NotoSansKhmer-LICENSE.txt`, `3rdParty/NotoSansSinhala-LICENSE.txt` | no |
| Font: Palatino Linotype (TeX Gyre Pagella) | `media/fonts/pala*.ttf`, `media/fonts/doc/PalatinoLinotype` | https://www.gust.org.pl/projects/e-foundry/tex-gyre | 1.103, changed | GUST Font License, LPPL-1.3c | yes | yes: `third-party.txt` | no |
| Font: Segoe MDL2 Assets (Fluent icons) | `media/fonts/segmdl2.ttf`, `media/doc/FluentIcons-LICENSE.txt` | https://github.com/microsoft/fluentui-system-icons | b9d852d0c2 | MIT | yes | yes: `third-party.txt` | no |
| Font: Selawik | `media/fonts/selawk*.ttf`, `media/fonts/doc/Selawik` | https://github.com/winjs/winstrap | 1.01 | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Source Sans Pro | `media/fonts/SourceSansPro-*.ttf`, `media/fonts/doc/SourceSansPro` | https://github.com/adobe-fonts/source-sans | 2.020 | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Symbol and Wingdings | `media/fonts/symbol.ttf`, `media/fonts/wingding.ttf` | https://www.winehq.org/ | 1.1 and 001.000 | LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, the source archive |
| Font: Tahoma (Bitstream Vera) | `media/fonts/tahoma*.ttf`, `media/fonts/doc/Tahoma` | https://www.winehq.org/ | 0.020 and 0.021 | LGPL-2.1-or-later, Bitstream-Vera | yes | yes: `third-party.txt` | yes, the source archive |
| Font: Terminal (UniVGA) | `media/fonts/UniVGA16.ttf`, `media/fonts/doc/UniVGA` | http://www.inp.nsk.su/~bolkhov/files/fonts/univga/ | 1.01 | X11 | yes | yes: `third-party.txt` | no |
| Font: Terminal, raster | `media/fonts/vgaoem.fon`, `media/fonts/doc/vgaoem` | XFree86, grischka | 2009 | X11 | yes | yes: `third-party.txt` | no |
| Font: Times New Roman (Liberation Serif) | `media/fonts/times*.ttf`, `media/fonts/doc/TimesNewRoman` | https://github.com/liberationfonts/liberation-fonts | 2.00.1, changed | OFL-1.1 | yes | yes: `third-party.txt` | no |
| Font: Trebuchet MS (Open Sans) | `media/fonts/trebuc*.ttf`, `media/fonts/doc/TrebuchetMS`, `media/fonts/doc/OpenSans` | http://www.google.com/fonts/specimen/Open+Sans | 1.10 | Apache-2.0 | yes | yes: `third-party.txt` | no |
| Font: Verdana (DejaVu Sans) | `media/fonts/verdana*.ttf`, `media/fonts/doc/Verdana` | http://dejavu.sourceforge.net | 2.37, changed | Bitstream-Vera | yes | yes: `third-party.txt` | no |
| FreeBSD HD Audio codec driver | `drivers/wdm/audio/drivers/hdaudio` | https://cgit.freebsd.org/src/tree/sys/dev/sound/pci/hda | 3fd55be | BSD-2-Clause | yes | yes: `third-party.txt` | no |
| FreeRDP | `submodules/freerdp`, `sdk/lib/3rdparty/freerdp`, `submodules/rdpserver-payload.cmake` | https://github.com/FreeRDP/FreeRDP | 3.32.0 | Apache-2.0 | optional | yes: `system32/rdpserver/licenses/FreeRDP-LICENSE` | no |
| FreeType | `sdk/lib/3rdparty/freetype` | https://freetype.org/ | 2.15.0 | FTL | yes | yes: `third-party.txt` | no |
| gears demo (wglgears) | `base/applications/cmdutils/wglgears` | Brian Paul, Mesa demos | not recorded | MIT | yes | yes: `third-party.txt` | no |
| glmark2 | `base/applications/cmdutils/glmark2` | https://github.com/glmark2/glmark2 | 2023.01 | GPL-3.0-or-later, SGI notice for src/scene-ideas | yes | yes: `third-party.txt` | yes, this repository |
| GNU adns | `sdk/lib/3rdparty/adns` | http://www.gnu.org/software/adns/ | 1.0 REV 5 | GPL-2.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| ICU | `submodules/icu-payload.cmake` | https://github.com/unicode-org/icu | 72.1 | Unicode-3.0 | no | not needed | no |
| ISC and OpenBSD DHCP client | `base/services/dhcpcsvc` | https://www.openbsd.org/ | not recorded | BSD-3-Clause | yes | yes: `third-party.txt` | no |
| JPEG XR reference codec | `sdk/lib/3rdparty/jxr` | https://gitlab.winehq.org/wine/wine/-/tree/wine-11.14/libs/jxr | Wine 11.14 | BSD-2-Clause | yes | yes: `third-party.txt` | no |
| KDE Breeze and Oxygen themes | `media/themes/KDE` | https://invent.kde.org/ | 41187965b3, 7bb154333d, fcadbab722, 2074e0f6af | LGPL-2.0-or-later, GPL-2.0-or-later, GPL-2.0-only for Oxygen.colors | yes | yes: `third-party.txt` | yes, this repository |
| Key click of the on-screen keyboard | `base/applications/osk/res/click.wav` | Midori Mizuno, for ReactOS | not recorded | GPL-2.0-or-later, as the program | yes | yes: `third-party.txt` | yes, this repository |
| libarchive (tar) | `submodules/libarchive`, `base/applications/cmdutils/tar` | https://libarchive.org/ | 3.8.12 | BSD-2-Clause | yes | yes: `system32/licenses/tar.txt` | no |
| LiberNT logo, mark and banner | `media/graphics/branding`, `bootloader/gui/assets/logo.rgba` | LiberNT | not recorded | all rights reserved, brand policy in TRADEMARK.md | yes | **no** | no |
| libgsm | `sdk/lib/3rdparty/libgsm` | http://www.quut.com/gsm/ | from Wine 11.14 | TU-Berlin-2.0 | yes | yes: `third-party.txt` | no |
| libime Pinyin dictionary | `base/ctf/liberpy/full.cmake` | https://github.com/fcitx/libime | 1.1.10+dict20250327-1 | LGPL-2.1-or-later | optional | yes: `LiberPy-LGPL-2.1.txt` | yes, the source archive |
| libjpeg | `dll/3rdparty/libjpeg` | http://www.ijg.org/ | 10 | IJG | yes | yes: `third-party.txt` | no |
| libmpg123 | `sdk/lib/3rdparty/libmpg123` | http://www.mpg123.de/ | 1.26.1 | LGPL-2.1-only | yes | yes: `third-party.txt` | yes, this repository |
| libpng | `dll/3rdparty/libpng` | http://libpng.sourceforge.net/ | 1.6.51 | libpng-2.0 | yes | yes: `third-party.txt` | no |
| libsamplerate | `sdk/lib/3rdparty/libsamplerate` | http://www.mega-nerd.com/SRC/ | 0.1.9 | BSD-2-Clause | yes | yes: `third-party.txt` | no |
| libtiff | `dll/3rdparty/libtiff` | http://www.simplesystems.org/libtiff/ | 4.7.1 | libtiff | yes | yes: `third-party.txt` | no |
| libxml2 | `sdk/lib/3rdparty/libxml2` | http://xmlsoft.org | 2.12.10 | MIT | yes | yes: `third-party.txt` | no |
| libxslt | `dll/3rdparty/libxslt` | http://xmlsoft.org | 1.1.45 | MIT | yes | yes: `third-party.txt` | no |
| linkedom and its packages | `sdk/lib/3rdparty/linkedom` | https://github.com/WebReflection/linkedom | 0.18.15 | ISC, MIT, BSD-2-Clause, Apache-2.0 | yes | yes: `third-party.txt` | no |
| Linux DRM helpers | `sdk/lib/drivers/drm` | https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git | 6addb4f38 | MIT | yes | yes: `third-party.txt` | no |
| Linux i915 data | `drivers/directx/hdgfx/core` | https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git | 21a7f44fd | MIT | yes | not needed: no code copied, only register and table facts restated in LiberNT code | no |
| Linux PowerVR driver | `drivers/directx/powervr/upstream` | https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git | 6addb4f38 | GPL-2.0-only OR MIT | riscv64 only | yes: `third-party.txt` | no |
| Linux VC4 validation code | `drivers/directx/rpi3vc4` | https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git | not recorded | MIT | arm64, arm only | yes: `third-party.txt` | no |
| litehtml with gumbo | `sdk/lib/3rdparty/litehtml` | https://github.com/litehtml/litehtml | 0.10 | BSD-3-Clause, Apache-2.0 for gumbo | yes | yes: `third-party.txt` | no |
| Little CMS | `sdk/lib/3rdparty/lcms2` | https://www.littlecms.com/ | 2.19 | MIT | yes | yes: `third-party.txt` | no |
| llhttp | `drivers/network/http/llhttp` | https://github.com/nodejs/llhttp | 9.4.3 | MIT | yes | yes: `third-party.txt` | no |
| LntGet artwork | `base/applications/cmdutils/lntget/res/lntget.png`, `base/applications/cmdutils/lntget/res/ICON-SOURCE.txt` | not recorded (pngegg.png) | not recorded | not recorded | no | not needed | no |
| Lucide icons | `base/applications/taskmgr/res/LICENSE-lucide.txt` | https://github.com/lucide-icons/lucide | 1.16.0 | ISC, MIT | yes | yes: `third-party.txt` | no |
| lunasvg | `sdk/lib/3rdparty/lunasvg` | https://github.com/sammycage/lunasvg | 3.5.0 | MIT | yes | yes: `third-party.txt` | no |
| lwext4 | `sdk/lib/3rdparty/lwext4` | https://github.com/gkostka/lwext4 | 58bcf89 | BSD-3-Clause, GPL-2.0-or-later for ext4_extent.c and ext4_xattr.c | yes | yes: `third-party.txt` | yes, this repository |
| lwIP | `drivers/network/tcpip/lwip` | https://savannah.nongnu.org/projects/lwip/ | 2.2.0 | BSD-3-Clause | yes | yes: `third-party.txt` | no |
| LZMA SDK | `sdk/lib/3rdparty/lzma` | https://www.7-zip.org/sdk.html | 19.00 | public domain | yes | not needed: public domain | no |
| Marvell SD8797 firmware | `drivers/network/dd/mrvlwifi/fw` | https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git | sd8797_uapsta.bin | Marvell binary redistribution licence | yes | yes: `third-party.txt`, `system32/drivers/mrvl/LICENCE.Marvell` | no |
| Mbed TLS | `dll/3rdparty/mbedtls` | https://github.com/Mbed-TLS/mbedtls | 3.6.7 | Apache-2.0 OR GPL-2.0-or-later | yes | yes: `third-party.txt` | no |
| MediaTek netr28ux Wi-Fi driver and firmware | `drivers/network/dd/netr28ux` | Microsoft Update Catalog | 5.1.38.0 | proprietary, MediaTek all rights reserved | amd64 only | **no** | no |
| Mesa 2.6 | `dll/opengl/mesa` | http://www.mesa3d.org | 2.6 | LGPL-2.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Mesa GLU | `dll/opengl/glu32` | https://gitlab.freedesktop.org/mesa/glu | 9.0.1 | SGI-B-2.0 | yes | yes: `third-party.txt` | no |
| Mesa hardware drivers | `submodules/mesa`, `dll/opengl/mesa_gallium` | https://github.com/LiberNT/libernt-mesa | branch ros-dev | MIT | arm64, arm only | yes: `third-party.txt` | no |
| Mesa software renderer (BasicRender) | `submodules/mesa-llvmpipe-payload.cmake`, `submodules/mesa-llvmpipe.cmake` | https://github.com/LiberNT/libernt-mesa | 26.2.2-2, with LLVM and DirectX-Headers | MIT, Apache-2.0 WITH LLVM-exception | optional | yes: `3rdParty/mesa-llvmpipe-licenses.zip` | no |
| Mesa VC4 driver, packaged | `dll/opengl/rpi3vc4ogl/rpi3vc4ogl.dll.tar.xz` | https://gitlab.freedesktop.org/mesa/mesa | 26.1.0-devel, e7f6c8ab7e with local changes | MIT | no | not needed | no |
| Microsoft CD-ROM class driver | `drivers/storage/class/cdrom` | https://github.com/microsoft/Windows-driver-samples | 96eb96d | MS-PL | yes | yes: `third-party.txt` | no |
| Microsoft CDFS driver | `drivers/filesystems/cdfs` | https://github.com/microsoft/Windows-driver-samples | f73e552 | MS-PL | yes | yes: `third-party.txt` | no |
| Microsoft ClassPnP library | `drivers/storage/class/classpnp` | https://github.com/microsoft/Windows-driver-samples | 88541f7 | MS-PL | yes | yes: `third-party.txt` | no |
| Microsoft Disk class driver | `drivers/storage/class/disk` | https://github.com/microsoft/Windows-driver-samples | 3428c5f | MS-PL | yes | yes: `third-party.txt` | no |
| Microsoft FastFAT driver | `drivers/filesystems/fastfat` | https://github.com/microsoft/Windows-driver-samples | 16022c5 | MS-PL | yes | yes: `third-party.txt` | no |
| Microsoft Universal C Runtime source | `sdk/lib/ucrt` | https://www.nuget.org/packages/Microsoft.Windows.SDK.CRTSource/10.0.22621.3 | 10.0.22621.3 | MIT | yes | yes: `third-party.txt` | no |
| mingw-w64 headers and start-up code | `sdk/lib/crt/startup`, `sdk/lib/crt/include/internal/mingw-w64` | https://www.mingw-w64.org/ | not recorded | public domain | yes | not needed: public domain | no |
| mkisofs | `sdk/tools/mkisofs/schilytools` | https://sourceforge.net/projects/schilytools/ | 2017-09-07 | CDDL-1.0 | no | not needed | no |
| MoreWaita icon | `media/graphics/user-folders/morewaita` | https://github.com/somepaulo/MoreWaita | 298968f878 | GPL-3.0-only | yes | yes: `third-party.txt` | yes, this repository |
| Network Adapter Class Extension | `drivers/network/netadaptercx` | https://github.com/microsoft/Network-Adapter-Class-Extension | 25H2 | MIT | yes | yes: `third-party.txt` | no |
| NFSv4.1 client for Windows | `base/services/nfsd`, `dll/3rdparty/libtirpc`, `dll/np/nfs`, `drivers/filesystems/nfs` | http://www.citi.umich.edu/projects/nfsv4/windows/readme.html | not recorded, imported 2017-06-18 | LGPL-2.1-or-later, BSD-3-Clause for libtirpc | yes | yes: `third-party.txt` | yes, this repository |
| OpenH264 API headers | `submodules/openh264`, `base/applications/systemsettings/res/OpenH264License.txt` | https://github.com/cisco/openh264 | 2.6.0 | BSD-2-Clause | no | not needed | no |
| OpenLDAP libraries | `sdk/lib/3rdparty/ldap` | https://www.openldap.org/ | from Wine 11.14 | OLDAP-2.8 | yes | yes: `third-party.txt` | no |
| OpenSSL | `submodules/openssl`, `sdk/lib/3rdparty/openssl` | https://github.com/openssl/openssl | 3.5.4 | Apache-2.0 | optional | yes: `system32/rdpserver/licenses/OpenSSL-LICENSE` | no |
| Oxygen icon | `media/graphics/user-folders/oxygen` | https://invent.kde.org/frameworks/oxygen-icons | acf76c74a1 | LGPL-3.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Papirus icons | `media/graphics/user-folders/papirus`, `dll/win32/shell32/res/icons/Icon_Licence/Papirus.txt` | https://github.com/PapirusDevelopmentTeam/papirus-icon-theme | bf539287ef | GPL-3.0-only | yes | yes: `third-party.txt` | yes, this repository |
| PCI ID database | `hal/arch/common/legacy/bus/pci_classes.ids`, `hal/arch/common/legacy/bus/pci_vendors.ids` | https://pci-ids.ucw.cz/ | 2026.01.31 | GPL-2.0-or-later OR BSD-3-Clause | yes | yes: `third-party.txt` | yes, this repository |
| ping | `base/applications/network/ping/ping.c` | Tim Crawford | 2015 | MIT | yes | yes: `third-party.txt` | no |
| plutovg | `sdk/lib/3rdparty/plutovg` | https://github.com/sammycage/plutovg | 1.3.3 | MIT, FTL for the rasterizer | yes | yes: `third-party.txt` | no |
| PowerVR Rogue firmware | `drivers/directx/powervr/fw` | https://gitlab.freedesktop.org/imagination/linux-firmware | rogue_36.29.52.182_v1.fw, 8a58f81 | Imagination binary redistribution licence | riscv64 only | yes: `third-party.txt` | no |
| PSEH | `sdk/lib/pseh` | KJK::Hyperion, ReactOS | 2008 | MIT | i386, amd64 only | yes: `third-party.txt` | no |
| Public Suffix List | `dll/win32/wininet/public_suffix_list.h` | https://publicsuffix.org/ | 2026-10-07 | MPL-2.0 | yes | yes: `third-party.txt` | yes, this repository |
| QuickJS-ng | `sdk/lib/3rdparty/quickjs` | https://github.com/quickjs-ng/quickjs | 0.18.0 | MIT | yes | yes: `third-party.txt` | no |
| Ralink RT2870 firmware | `drivers/network/dd/rt2800usb/fw` | https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git | rt2870.bin, 20260319 | Ralink binary redistribution licence | optional | yes: `third-party.txt`, `3rdParty/LICENCE.ralink-firmware.txt` | no |
| Raspberry Pi 5 test music | `base/applications/cmdutils/rpi5audiotest` | not recorded | 2026-08-31 | not recorded | no | not needed | no |
| Raspberry Pi boot firmware | `media/boot/rpi/bootcode.bin`, `media/boot/rpi/start*.elf`, `media/boot/rpi/fixup*.dat`, `media/boot/rpi/LICENCE.broadcom` | https://github.com/raspberrypi/firmware | not recorded | Broadcom binary redistribution licence, Raspberry Pi devices only | arm64, arm only | yes: `third-party.txt` | no |
| Raspberry Pi device trees and overlays | `media/boot/rpi/*.dtb`, `media/boot/rpi/overlays` | https://github.com/raspberrypi/linux | 359f37f0fa, from raspberrypi/firmware e57538c91b | GPL-2.0-only | arm64, arm only | yes: `third-party.txt` | yes, the source archive |
| Raspberry Pi UEFI firmware | `media/boot/rpi/RPI*_EFI.fd`, `media/boot/rpi/LICENCE.trusted-firmware` | https://github.com/pftf/RPi4, https://github.com/tianocore/edk2-platforms, https://github.com/ARM-software/arm-trusted-firmware | Pi 4: v1.53. Pi 3 and Pi 5: own builds, version not recorded | BSD-2-Clause-Patent, BSD-3-Clause | arm64, arm only | yes: `third-party.txt` | no |
| Raspberry Pi Windows drivers | `drivers/platform/rpi3winsync` | https://github.com/raspberrypi/windows-drivers | 88ee238c9d | MIT, binary terms of Broadcom for bspfiles | yes | yes: `third-party.txt`, `system32/drivers/bcmgenet.LICENSE` | no |
| rdesktop (mstsc) | `base/applications/mstsc` | https://github.com/rdesktop/rdesktop | 1.8.3 | GPL-3.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Realtek RTL8852B firmware | `drivers/network/dd/rtw8852bs/fw` | https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git | rtw8852b_fw-2.bin, 20260319 | Realtek binary redistribution licence | optional | yes: `third-party.txt`, `3rdParty/LICENCE.rtlwifi_firmware.txt` | no |
| Realtek rtw89 parts | `drivers/network/dd/rtw8852bs/COPYING.rtw89` | https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git | not recorded | GPL-2.0-only OR BSD-3-Clause | optional | yes: `third-party.txt` | no |
| sklhdaudbus | `drivers/wdm/audio/hdaudbus` | https://github.com/coolstar/sklhdaudbus | 5477b93 | BSD-3-Clause | yes | yes: `third-party.txt` | no |
| SQLite | `sdk/lib/3rdparty/sqlite` | https://sqlite.org | 3.51.1 | blessing | yes | not needed: public domain | no |
| sRGB colour profile | `dll/win32/mscms/srgb2014.icc` | https://www.color.org/srgbprofiles.xalter | sRGB2014 | ICC profile terms | yes | not needed: the ICC lets anyone copy and distribute the profile without conditions | no |
| Start button pictures | `media/graphics/start-button` | not recorded | 2026-09-13 | not recorded | yes | **no** | no |
| STLport | `sdk/lib/3rdparty/stlport`, `sdk/include/c++/stlport` | http://stlport.sourceforge.net/ | 5.2.1 | STLport terms | yes | yes: `third-party.txt` | no |
| SymCrypt | `sdk/lib/3rdparty/symcrypt` | https://github.com/microsoft/SymCrypt | 103.11.0, from Wine 11.14 | MIT | yes | yes: `third-party.txt` | no |
| Tango icons | `*/Tango.txt`, `dll/win32/shell32/res/avis`, `dll/win32/shell32/res/icons/Icon_Licence/COPYING`, `dll/win32/setupapi/res/Icon_Licence/COPYING` | http://tango.freedesktop.org/ | not recorded | CC-BY-SA-2.5 | yes | yes: `third-party.txt` | no |
| U-Boot and OpenSBI for the SpacemiT K1 | `media/boot/spacemit-k1` | https://github.com/spacemit-com/uboot-2022.10, https://github.com/spacemit-com/opensbi | 7f51f4453f and fc02b891b1 | GPL-2.0-or-later, BSD-2-Clause for OpenSBI | riscv64 only | yes: `third-party.txt` | yes, the source archive |
| U-Boot and OpenSBI for the StarFive JH7110 | `media/boot/starfive-jh7110` | https://github.com/u-boot/u-boot, https://github.com/riscv-software-src/opensbi | 0a55b098d6 and 6ad246a149 | GPL-2.0-or-later, BSD-2-Clause for OpenSBI | riscv64 only | yes: `third-party.txt` | yes, the source archive |
| U-Boot for the Raspberry Pi 3 | `media/boot/rpi-arm` | https://source.denx.de/u-boot/u-boot.git | 0a55b098d6 | GPL-2.0-or-later | arm only | yes: `third-party.txt` | yes, the source archive |
| Unicode CLDR time zone names | `dll/win32/windows.globalization/time_zone_names.h` | https://cldr.unicode.org | 48 | Unicode-3.0 | yes | yes: `third-party.txt` | no |
| vcruntime and vcstartup | `sdk/lib/vcruntime`, `sdk/lib/vcstartup` | Timo Kreuzer, ReactOS | 2024 | MIT | yes | yes: `third-party.txt` | no |
| virglrenderer and libepoxy (lxgpu) | `submodules/lxgpu.cmake` | https://gitlab.freedesktop.org/virgl/virglrenderer, https://github.com/anholt/libepoxy | 1.1.1 and 1.5.10 | MIT | optional | yes: `3rdParty/lxgpu-licenses.zip` | no |
| VirtIO library and NetKVM | `sdk/lib/drivers/virtio`, `drivers/network/dd/netkvm` | https://github.com/virtio-win/kvm-guest-drivers-windows | 4c4d181 and 5e01b36 | BSD-3-Clause | yes | yes: `third-party.txt` | no |
| vkd3d | `sdk/lib/3rdparty/vkd3d` | https://gitlab.winehq.org/wine/vkd3d | 2.0, from Wine 11.14 | LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Wallpaper: Blue Horizon | `modules/wallpapers/BlueHorizon.png` | not recorded | not recorded | not recorded | yes | **no** | no |
| Wallpaper: Fog Ridge | `modules/wallpapers/Fog Ridge.jpg` | https://www.pexels.com/photo/34169628/ | 2026-11-13 | Pexels License | yes | **no** | no |
| Wallpaper: Misty Forest | `modules/wallpapers/Misty Forest.jpg`, `modules/wallpapers/LICENSE.txt` | https://unsplash.com/photos/JEgC_sk19To | 2026-10-11 | Unsplash License | yes | not needed: the licence asks for none; the origin is in Web/Wallpaper/LICENSE.txt | no |
| Wallpaper: Sunlit Meadow | `modules/wallpapers/Sunlit Meadow.jpg` | not recorded (8220trolley.jpg) | not recorded | not recorded | yes | **no** | no |
| Wallpapers from Magnific (Freepik) | `modules/wallpapers/Calm Lake.jpg`, `modules/wallpapers/Feather Droplets.jpg`, `modules/wallpapers/Forest Canopy.jpg`, `modules/wallpapers/Lake Mountains.jpg`, `modules/wallpapers/Lugano Reflections.jpg`, `modules/wallpapers/Modern Villa.jpg`, `modules/wallpapers/Mountain Lake.jpg`, `modules/wallpapers/Night Sky.jpg`, `modules/wallpapers/Oil and Water.jpg`, `modules/wallpapers/Plant Textures.jpg`, `modules/wallpapers/Rain Lights.jpg`, `modules/wallpapers/Sea Bridge.*` | https://www.magnific.com/ | not recorded | Magnific terms of use | yes | **no** | no |
| Wayland protocols | `subsystems/linux/lxwayland/protocols` | https://gitlab.freedesktop.org/wayland/wayland-protocols | not recorded | MIT | yes | yes: `third-party.txt` | no |
| wimlib | `sdk/lib/3rdparty/wimlib` | https://wimlib.net/ | 1.14.5 | LGPL-2.1-or-later OR GPL-3.0-or-later | yes | yes: `third-party.txt` | yes, this repository |
| win-iconv | `sdk/lib/3rdparty/libwin-iconv` | https://github.com/win-iconv/win-iconv | 8765259 | public domain | yes | not needed: public domain | no |
| Windows 8 style: pictures from Windows 8.1 | `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_CLOSEBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_MINBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_MAXBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_RESTOREBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_FLYOUTBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_SHOWDESKTOP*.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/NORMAL_TASKBANDBUTTON*.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_CLOSEBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_MINBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_MAXBUTTON.bmp`, `media/themes/Win8/win8.msstyles/bitmaps/LIGHT_RESTOREBUTTON.bmp` | aero.msstyles of Microsoft Windows 8.1 | Windows 8.1 | proprietary, Microsoft all rights reserved | yes | **no** | no |
| Windows Driver Frameworks | `sdk/lib/drivers/wdf` | https://github.com/microsoft/Windows-Driver-Frameworks | d9c6040 | MIT | yes | yes: `third-party.txt` | no |
| Windows Implementation Libraries | `sdk/include/libernt/wil` | https://github.com/microsoft/wil | not recorded | MIT | yes | yes: `third-party.txt` | no |
| Wine | `media/doc/WINESYNC.txt`, `dll/directx/wine`, `dll/win32/pidgen/bink.bin`, `sdk/lib/3rdparty/libwine`, `sdk/lib/3rdparty/strmbase` | https://www.winehq.org/ | each module: media/doc/WINESYNC.txt | LGPL-2.1-or-later | yes | yes: `third-party.txt` | yes, this repository |
| Wine code in win32k | `subsystems/win/win32k/gdi/ntgdi/region.c`, `subsystems/win/win32k/gdi/gdi32/wine` | https://www.winehq.org/ | not recorded | LGPL-2.1-or-later, MIT | yes | yes: `third-party.txt` | yes, this repository |
| WinSock kernel layer (netio) | `drivers/network/netio` | Johannes Khoshnazar-Thoma | 2025 | MIT | yes | yes: `third-party.txt` | no |
| WinUI 3 | `submodules/winui` | https://github.com/microsoft/microsoft-ui-xaml | 19b8658, Windows App SDK 2.7.2 | MIT | no | not needed | no |
| WOFF2 decoder | `sdk/lib/3rdparty/woff2` | https://github.com/google/woff2 | 1.0.2 | MIT | yes | yes: `third-party.txt` | no |
| XZ Utils (liblzma) | `submodules/xz` | https://tukaani.org/xz/ | 5.8.5 | 0BSD | yes | yes: `system32/licenses/tar.txt` | no |
| zlib | `sdk/lib/3rdparty/zlib` | http://www.zlib.net | 1.4 | Zlib | yes | yes: `third-party.txt` | no |
| Zstandard compressor | `submodules/zstd` | https://github.com/facebook/zstd | 1.5.7 | BSD-3-Clause OR GPL-2.0-only | yes | yes: `system32/licenses/tar.txt` | no |
| Zstandard decompressor | `sdk/lib/3rdparty/zstd` | https://github.com/facebook/zstd | 1.5.7 | BSD-3-Clause OR GPL-2.0-only | yes | yes: `third-party.txt` | no |
