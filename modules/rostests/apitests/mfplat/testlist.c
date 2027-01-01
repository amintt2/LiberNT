#define STANDALONE
#include <apitest.h>

extern void func_AacEncoder(void);
extern void func_ByteStreamClose(void);
extern void func_D3D12Surface(void);
extern void func_DeviceHandles(void);
extern void func_DxgiSurfaceLength(void);
extern void func_EngineEvents(void);
extern void func_FileByteStream(void);
extern void func_H264Encoder(void);
extern void func_MediaBufferWrapper(void);
extern void func_MuxStream(void);
extern void func_PluginControl(void);
extern void func_ResolverFailure(void);
extern void func_SerializeAttributes(void);
extern void func_SinkWriter(void);
extern void func_StreamOwnership(void);
extern void func_TransformEnumLeak(void);
extern void func_WaveSource(void);
extern void func_VideoFormats(void);
extern void func_Wrappers(void);

const struct test winetest_testlist[] =
{
    { "AacEncoder", func_AacEncoder },
    { "ByteStreamClose", func_ByteStreamClose },
    { "D3D12Surface", func_D3D12Surface },
    { "DeviceHandles", func_DeviceHandles },
    { "DxgiSurfaceLength", func_DxgiSurfaceLength },
    { "EngineEvents", func_EngineEvents },
    { "FileByteStream", func_FileByteStream },
    { "H264Encoder", func_H264Encoder },
    { "MediaBufferWrapper", func_MediaBufferWrapper },
    { "MuxStream", func_MuxStream },
    { "PluginControl", func_PluginControl },
    { "ResolverFailure", func_ResolverFailure },
    { "SerializeAttributes", func_SerializeAttributes },
    { "SinkWriter", func_SinkWriter },
    { "StreamOwnership", func_StreamOwnership },
    { "TransformEnumLeak", func_TransformEnumLeak },
    { "WaveSource", func_WaveSource },
    { "VideoFormats", func_VideoFormats },
    { "Wrappers", func_Wrappers },
    { 0, 0 }
};
