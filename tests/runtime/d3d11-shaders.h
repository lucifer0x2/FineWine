/* What the d3d11-*.c tests share: CHECK ends the program at a call that failed, the rest makes shaders from HLSL. Include it behind
 * d3d11.h and d3dcompiler.h, with COBJMACROS defined. SHADER takes the HLSL from `code` and the device from `device`. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("line %d: %08lx\n", __LINE__, (long)hr_); exit(1); } } while (0)

static inline ID3DBlob *compile_hlsl(const char *hlsl, const char *entry, const char *profile, const D3D_SHADER_MACRO *macros)
{
    ID3DBlob *blob = NULL, *errors = NULL;
    if (SUCCEEDED(D3DCompile(hlsl, strlen(hlsl), "test", macros, NULL, entry, profile, 0, 0, &blob, &errors))) return blob;
    printf("%s: %s\n", entry, errors ? (char *)ID3D10Blob_GetBufferPointer(errors) : "?");
    exit(1);
}

/* kind is Vertex, Pixel, Compute, Geometry, Hull or Domain */
#define SHADER_FROM(kind, blob, out) \
    CHECK(ID3D11Device_Create##kind##Shader(device, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, out))
#define SHADER_WITH(kind, entry, profile, macros, out) \
    do { ID3DBlob *blob_ = compile_hlsl(code, entry, profile, macros); SHADER_FROM(kind, blob_, out); ID3D10Blob_Release(blob_); } while (0)
/* The variable has the name of the function in HLSL. */
#define SHADER(kind, name, profile) SHADER_WITH(kind, #name, profile, NULL, &name)
