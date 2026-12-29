#pragma once

#if defined(_WIN32) || defined(_WIN64)

#ifndef __QSV_VPL_HWManagerS_H__
#define __QSV_VPL_HWManagerS_H__
#endif

#ifndef __QSV_VPL_COMMON_UTILS_H__
#include "common_utils.hpp"
#endif
#ifndef __QSV_VPL_EXT_BUF_MANAGER_H__
#include "ext_buf_manager.hpp"
#endif
#include <unordered_map>

extern "C" {
#include <obs.h>
}
class HWManager {
public:
  HWManager();
  ~HWManager();

  void ReleaseDevice();
  // leak path only: forget the static device without Release (the leaked
  // session still references it; Release would block on the wedged GPU)
  void AbandonDevice();
  void ReleaseTexturePool();

  mfxStatus CreateDevice(int dxgiAdapterIndex);
  mfxStatus CopyTexture(mfxSurfaceD3D11Tex2D &OuterTexture, void *TextureHandle,
                        mfxU64 LockKey, mfxU64 *NextKey,
                        ID3D11Texture2D *DstTexture = nullptr);

  mfxStatus AllocateTexturePool(MFXVideoParam &EncodeParams, mfxU16 NumSurfaces = 0);

  const std::vector<ID3D11Texture2D *> &GetTexturePool() const {
    return HWTexturePool;
  }

  size_t GetLastTextureIndex() const {
    return (HWTextureCounter == 0) ? HWTexturePool.size() - 1
                                   : HWTextureCounter - 1;
  }

  static inline int HWEncoderCounter = 0;
  static inline mfxHDL HWDeviceHandle = nullptr;

private:

  struct handled_texture {
    ID3D11Texture2D *Texture;
    IDXGIKeyedMutex *KeyedMutex;
  };

  IDXGIAdapter *GetIntelDeviceAdapterHandle(int dxgiAdapterIndex);
  mfxStatus FreeTexturePool();
  mfxStatus FreeHandledTexturePool();

  int HWTextureCounter;

  std::vector<ID3D11Texture2D *> HWTexturePool;
  std::unordered_map<uint32_t, handled_texture> HWHandledTexturePool;

  static inline ID3D11Device *HWDevice;
  static inline ID3D11DeviceContext *HWContext;
  static inline IDXGIFactory2 *HWFactory;
  static inline IDXGIAdapter *HWAdapter;
};
#endif