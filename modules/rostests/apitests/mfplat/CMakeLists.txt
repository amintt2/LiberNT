
add_executable(mfplat_apitest AacEncoder.c ByteStreamClose.c D3D12Surface.c DxgiSurfaceLength.c EngineEvents.c FileByteStream.c H264Encoder.c MediaBufferWrapper.c MuxStream.c PluginControl.c ResolverFailure.c SerializeAttributes.c SinkWriter.c StreamOwnership.c VideoFormats.c Wrappers.c testlist.c)
set_module_type(mfplat_apitest win32cui)
target_link_libraries(mfplat_apitest uuid mfuuid wmcodecdspuuid ${PSEH_LIB})
add_importlibs(mfplat_apitest combase mf mfplat mfreadwrite d3d11 dxgi rtworkq ole32 oleaut32 advapi32 msvcrt kernel32)
add_rostests_file(TARGET mfplat_apitest)
