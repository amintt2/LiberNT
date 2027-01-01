/*
 * Copyright 2023 Ziqing Hui for CodeWeavers
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

#include "mfsrcsnk_private.h"

#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

static HRESULT WINAPI file_sink_class_factory_CreateInstance(IClassFactory *iface, IUnknown *outer, REFIID riid, void **out)
{
    struct sink_class_factory *factory = sink_class_factory_from_IClassFactory(iface);

    TRACE("iface %p, outer %p, riid %s, out %p.\n", iface, outer, debugstr_guid(riid), out);

    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;

    return IMFSinkClassFactory_QueryInterface(&factory->IMFSinkClassFactory_iface, riid, out);
}

static const IClassFactoryVtbl file_sink_class_factory_vtbl =
{
    class_factory_QueryInterface,
    class_factory_AddRef,
    class_factory_Release,
    file_sink_class_factory_CreateInstance,
    class_factory_LockServer,
};

static HRESULT WINAPI mp3_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return mp3_sink_create(bytestream, audio_type, out);
}

static const IMFSinkClassFactoryVtbl mp3_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    mp3_sink_factory_CreateMediaSink,
};

struct sink_class_factory mp3_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&mp3_sink_factory_vtbl},
};

IClassFactory *mp3_sink_class_factory = &mp3_sink_factory.IClassFactory_iface;

static HRESULT WINAPI mpeg4_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return mpeg4_sink_create(bytestream, video_type, audio_type, out);
}

static const IMFSinkClassFactoryVtbl mpeg4_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    mpeg4_sink_factory_CreateMediaSink,
};

struct sink_class_factory mpeg4_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&mpeg4_sink_factory_vtbl},
};

IClassFactory *mpeg4_sink_class_factory = &mpeg4_sink_factory.IClassFactory_iface;

static HRESULT WINAPI threegp_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return threegp_sink_create(bytestream, video_type, audio_type, out);
}

static const IMFSinkClassFactoryVtbl threegp_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    threegp_sink_factory_CreateMediaSink,
};

static struct sink_class_factory threegp_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&threegp_sink_factory_vtbl},
};

IClassFactory *threegp_sink_class_factory = &threegp_sink_factory.IClassFactory_iface;

static HRESULT WINAPI fragmented_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return fragmented_sink_create(bytestream, video_type, audio_type, out);
}

static const IMFSinkClassFactoryVtbl fragmented_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    fragmented_sink_factory_CreateMediaSink,
};

static struct sink_class_factory fragmented_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&fragmented_sink_factory_vtbl},
};

IClassFactory *fragmented_sink_class_factory = &fragmented_sink_factory.IClassFactory_iface;

static HRESULT WINAPI avi_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return avi_sink_create(bytestream, video_type, audio_type, out);
}

static const IMFSinkClassFactoryVtbl avi_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    avi_sink_factory_CreateMediaSink,
};

static struct sink_class_factory avi_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&avi_sink_factory_vtbl},
};

IClassFactory *avi_sink_class_factory = &avi_sink_factory.IClassFactory_iface;

static HRESULT WINAPI ac3_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return ac3_sink_create(bytestream, audio_type, out);
}

static const IMFSinkClassFactoryVtbl ac3_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    ac3_sink_factory_CreateMediaSink,
};

static struct sink_class_factory ac3_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&ac3_sink_factory_vtbl},
};

IClassFactory *ac3_sink_class_factory = &ac3_sink_factory.IClassFactory_iface;

static HRESULT WINAPI adts_sink_factory_CreateMediaSink(IMFSinkClassFactory *iface, IMFByteStream *bytestream,
        IMFMediaType *video_type, IMFMediaType *audio_type, IMFMediaSink **out)
{
    TRACE("iface %p, bytestream %p, video_type %p, audio_type %p, out %p.\n", iface, bytestream, video_type, audio_type, out);
    return adts_sink_create(bytestream, audio_type, out);
}

static const IMFSinkClassFactoryVtbl adts_sink_factory_vtbl =
{
    sink_class_factory_QueryInterface,
    sink_class_factory_AddRef,
    sink_class_factory_Release,
    adts_sink_factory_CreateMediaSink,
};

static struct sink_class_factory adts_sink_factory =
{
    {&file_sink_class_factory_vtbl},
    {&adts_sink_factory_vtbl},
};

IClassFactory *adts_sink_class_factory = &adts_sink_factory.IClassFactory_iface;
