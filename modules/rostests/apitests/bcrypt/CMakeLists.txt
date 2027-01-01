
add_executable(bcrypt_apitest Aead.c Configuration.c Curve25519.c DeriveKey.c HashAlgorithms.c ImportBounds.c
               KeyChecks.c KeyDerivation.c KeyExport.c LegacyBlob.c ObjectState.c Provider.c
               ResolveProviders.c RsaPadding.c testlist.c)
set_module_type(bcrypt_apitest win32cui)
add_importlibs(bcrypt_apitest bcrypt advapi32 msvcrt kernel32)
add_rostests_file(TARGET bcrypt_apitest)
