Wallpapers
===========

The pictures made for LiberNT (author "LiberNT" below) are 3840 x 2160 JPEG
files. Each has a 1920 x 1080 twin of the same name in the 1080p folder, for
slower machines; the Background page of Settings offers the one that suits the
screen. A picture named "NAME Light" and one named "NAME Dark" form a pair:
Settings switches between the two when the light or dark mode changes.

The other JPEG wallpapers are resampled to 1920 px wide (Lanczos) and
re-encoded as progressive JPEG at quality 82 with metadata stripped. See
LICENSE.txt for the governing terms, current clearance status, and required
provenance record.

|-------------------------|--------------|-----------------|-------------------------|
| Filename                | License      | Author          | Origin                  |
|-------------------------|--------------|-----------------|-------------------------|
| Blades.jpg              | CC0-1.0      | LiberNT         | source folder           |
| Dunes Dark.jpg          | CC0-1.0      | LiberNT         | source folder           |
| Dunes Light.jpg         | CC0-1.0      | LiberNT         | source folder           |
| Veil Dark.jpg           | CC0-1.0      | LiberNT         | source folder           |
| Veil Light.jpg          | CC0-1.0      | LiberNT         | source folder           |
| Calm Lake.jpg           | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Feather Droplets.jpg    | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Forest Canopy.jpg       | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Lake Mountains.jpg      | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Lugano Reflections.jpg  | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Modern Villa.jpg        | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Mountain Lake.jpg       | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Night Sky.jpg           | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Oil and Water.jpg       | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Plant Textures.jpg      | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Rain Lights.jpg         | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Sea Bridge.jpg          | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Sea Bridge.png          | Restricted*  | Unrecorded      | magnific.com (Freepik)  |
| Sunlit Meadow.jpg        | Unrecorded   | Unrecorded      | User supplied          |
| Misty Forest.jpg        | Unsplash     | Daniil Silantev | unsplash.com            |
| Fog Ridge.jpg           | Pexels       | raulling        | pexels.com              |
|-------------------------|--------------|-----------------|-------------------------|

* The exact content type and account tier are not recorded. These images must
not be pushed to upstream ReactOS or shipped in a public release until the
per-file redistribution rights required by LICENSE.txt are documented.

"Sunlit Meadow.jpg" was supplied as "8220trolley.jpg" and resampled to
1920 x 1239 using the same JPEG settings as the other wallpapers.
Its size is 321,869 bytes, down from 2,274,011 bytes. Its author and license
have not been supplied; the provenance record is in LICENSE.txt.

"Misty Forest.jpg" is the Unsplash photo "A bird flying over a forest at
night" by Daniil Silantev, free to use under the Unsplash License. It was
resampled from 4297 x 2792 to 1920 x 1248 using the same JPEG settings as the
other wallpapers. Its provenance record is in LICENSE.txt.

"Fog Ridge.jpg" is the Pexels photo of fog drifting across a conifer ridge by
the contributor "raulling", free to use under the Pexels License. It was
resampled from 7000 x 4667 to 1920 x 1280 using the same JPEG settings as the
other wallpapers. Its size is 324,085 bytes, down from 4,742,546 bytes. Its
provenance record is in LICENSE.txt.

"Veil Dark" is the default wallpaper, because the dark mode is the default.
Changing it means updating HKCU Control Panel\Desktop\Wallpaper in
image/data/hivedef.inf.

Making the LiberNT pictures again needs Blender 5.0, ffmpeg, and Python with
NumPy and Pillow. From a folder with "masters" and "source" side by side:

    blender -b --factory-startup -P source/render.py -- voiles dark 3840 96 masters/voiles-dark.png
    python source/finish.py voiles-dark "Veil Dark"

The first command renders the scene in five columns, the second joins them and
writes finals/NAME.jpg and finals/1080p/NAME.jpg. The scenes are voiles (Veil),
lames (Blades, dark) and dunes (Dunes); strates, monts, soie and mer are drafts
without a picture here.

The wallpapers are included in every built image.
