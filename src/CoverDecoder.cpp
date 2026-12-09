#include "CoverDecoder.h"

#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace av
{
std::shared_ptr<const CoverImage> DecodeCoverImage(IStream* stream, int maxSide)
{
    if (stream == nullptr)
        return nullptr;

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)))
        return nullptr;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame)))
        return nullptr;
    UINT w = 0;
    UINT h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0)
        return nullptr;

    IWICBitmapSource* source = frame.Get();
    ComPtr<IWICBitmapScaler> scaler;
    const UINT longest = (std::max)(w, h);
    if (maxSide > 0 && longest > static_cast<UINT>(maxSide))
    {
        const double scale = static_cast<double>(maxSide) / longest;
        const UINT sw = (std::max)(1u, static_cast<UINT>(w * scale + 0.5));
        const UINT sh = (std::max)(1u, static_cast<UINT>(h * scale + 0.5));
        if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
            SUCCEEDED(scaler->Initialize(frame.Get(), sw, sh, WICBitmapInterpolationModeFant)))
        {
            source = scaler.Get();
            w = sw;
            h = sh;
        }
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(source, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                     WICBitmapPaletteTypeCustom)))
        return nullptr;

    auto image = std::make_shared<CoverImage>();
    image->width = static_cast<int>(w);
    image->height = static_cast<int>(h);
    const UINT stride = w * 4;
    image->pixels.resize(static_cast<size_t>(stride) * h);
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(image->pixels.size()), image->pixels.data())))
        return nullptr;
    return image;
}

bool SameCoverPixels(const CoverImage* a, const CoverImage* b)
{
    if (a == b)
        return true;
    if (a == nullptr || b == nullptr)
        return false;
    return a->width == b->width && a->height == b->height && a->pixels == b->pixels;
}

} // namespace av
