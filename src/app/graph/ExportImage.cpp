// PNG / image export (moved verbatim from main.cpp).
#include "app/AppShared.h"
#include "platform/AppPaths.h"

// The macOS build has no MediaDecodePortable.cpp (which owns tinyexr on
// Windows and Linux), so the EXR writer's implementation lives here there.
#if defined(__APPLE__)
#define TINYEXR_USE_MINIZ 1
#define TINYEXR_IMPLEMENTATION
#endif
#include "tinyexr.h"

namespace app
{
   // `keepPixels`, when given, receives the RGBA8 rows exactly as read back
   // (bottom row first), so a caller can measure the frame it just wrote.
   void ExportImage(INode* out, const std::string& path, int jpgQuality,
                    std::vector<unsigned char>* keepPixels, int outputIndex)
   {
      int w = out->GetOutputWidth();
      int h = out->GetOutputHeight();
      if (w <= 0 || h <= 0)
         return;

      std::vector<unsigned char> pixels(w * h * 4);
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      GLuint fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out->GetOutputTexture(outputIndex), 0);
      glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      glDeleteFramebuffers(1, &fbo);

      // Top row first for the file. stb's flip flag is global and the tile store encodes paint tiles on a worker
      // thread, so the rows are flipped here instead of with stbi_flip_vertically_on_write.
      std::vector<unsigned char> topFirst(pixels.size());
      for (int y = 0; y < h; y++)
         std::memcpy(&topFirst[(size_t)y * w * 4], &pixels[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);

      std::string lowerPath = path;
      for (char& c : lowerPath) c = (char)tolower((unsigned char)c);

      if (lowerPath.length() >= 4 && (lowerPath.rfind(".jpg") == lowerPath.length() - 4 || lowerPath.rfind(".jpeg") == lowerPath.length() - 5))
      {
         // Convert RGBA to RGB for JPEG compatibility
         std::vector<unsigned char> rgb(w * h * 3);
         for (int i = 0; i < w * h; i++)
         {
            rgb[i * 3 + 0] = topFirst[i * 4 + 0];
            rgb[i * 3 + 1] = topFirst[i * 4 + 1];
            rgb[i * 3 + 2] = topFirst[i * 4 + 2];
         }
         // Encode in memory so the credit comment can go in before the file is written.
         std::vector<uint8_t> jpg;
         stbi_write_jpg_to_func(
            [](void* ctx, void* data, int size)
            {
               auto* bytes = static_cast<std::vector<uint8_t>*>(ctx);
               bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
            },
            &jpg, w, h, 3, rgb.data(), jpgQuality);
         if (!jpg.empty())
         {
            jpg = Provenance::StampJpeg(jpg.data(), jpg.size());
            if (FILE* f = AppPaths::OpenFile(path, "wb"))
            {
               std::fwrite(jpg.data(), 1, jpg.size(), f);
               std::fclose(f);
            }
         }
      }
      else
      {
         std::vector<uint8_t> png;
         stbi_write_png_to_func(
            [](void* ctx, void* data, int size)
            {
               auto* bytes = static_cast<std::vector<uint8_t>*>(ctx);
               bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
            },
            &png, w, h, 4, topFirst.data(), w * 4);
         if (!png.empty())
         {
            png = Provenance::StampPng(png.data(), png.size());
            if (FILE* f = AppPaths::OpenFile(path, "wb"))
            {
               std::fwrite(png.data(), 1, png.size(), f);
               std::fclose(f);
            }
         }
      }
      if (keepPixels != nullptr)
         keepPixels->swap(pixels);
   }


   // A node's image output as top-row-first RGBA8, straight alpha. Returns false when the node has
   // no image there. `opaque` forces alpha to 255 (the picture without its transparency).
   bool ReadNodeImageRgba8(INode* node, int outputIndex, bool opaque, int& w, int& h, std::vector<unsigned char>& rgba)
   {
      w = node->GetOutputWidth();
      h = node->GetOutputHeight();
      const unsigned int tex = node->GetOutputTexture(outputIndex);
      if (w <= 0 || h <= 0 || tex == 0)
         return false;
      std::vector<unsigned char> bottomFirst((size_t)w * h * 4);
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      GLuint fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, bottomFirst.data());
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      glDeleteFramebuffers(1, &fbo);
      rgba.resize(bottomFirst.size());
      for (int y = 0; y < h; y++)
         std::memcpy(&rgba[(size_t)y * w * 4], &bottomFirst[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4);
      if (opaque)
         for (size_t i = 3; i < rgba.size(); i += 4)
            rgba[i] = 255;
      return true;
   }


   // Top-row-first RGBA8 to a PNG that says it is sRGB (stb writes no colour
   // chunk of its own).
   bool WriteSrgbPng(const std::string& path, int w, int h, const unsigned char* rgba)
   {
      std::vector<uint8_t> png;
      stbi_flip_vertically_on_write(0);
      const int ok = stbi_write_png_to_func(
         [](void* ctx, void* data, int size)
         {
            auto* bytes = static_cast<std::vector<uint8_t>*>(ctx);
            bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
         },
         &png, w, h, 4, rgba, w * 4);
      if (!ok || png.empty())
         return false;
      // Credit chunks first, then the sRGB tag, so sRGB sits right after IHDR where
      // readers (and headless_smoke.sh) look for it; both insert straight after IHDR.
      png = Provenance::StampPng(png.data(), png.size());
      png = ContactSheet::TagSrgb(png);
      FILE* f = AppPaths::OpenFile(path, "wb");
      if (f == nullptr)
         return false;
      const bool wrote = std::fwrite(png.data(), 1, png.size(), f) == png.size();
      std::fclose(f);
      return wrote;
   }


   // True when the node's output texture holds more than 8 bits per channel (RGBA16F / RGBA32F),
   // i.e. when a 16-bit PNG carries real precision instead of padded bytes.
   bool NodeImageIsFloat(INode* node, int outputIndex)
   {
      const unsigned int tex = node->GetOutputTexture(outputIndex);
      if (tex == 0)
         return false;
      GLint prev = 0, fmt = 0;
      glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
      glBindTexture(GL_TEXTURE_2D, tex);
      glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_INTERNAL_FORMAT, &fmt);
      glBindTexture(GL_TEXTURE_2D, (GLuint)prev);
      return fmt == GL_RGBA16F || fmt == GL_RGBA32F;
   }


   // Same readback as ReadNodeImageRgba8 at 16 bits per channel, top row first, native endian.
   bool ReadNodeImageRgba16(INode* node, int outputIndex, bool opaque, int& w, int& h, std::vector<uint16_t>& rgba)
   {
      w = node->GetOutputWidth();
      h = node->GetOutputHeight();
      const unsigned int tex = node->GetOutputTexture(outputIndex);
      if (w <= 0 || h <= 0 || tex == 0)
         return false;
      std::vector<uint16_t> bottomFirst((size_t)w * h * 4);
      GLint prevFbo = 0;
      glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
      GLuint fbo = 0;
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_SHORT, bottomFirst.data());
      glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
      glDeleteFramebuffers(1, &fbo);
      rgba.resize(bottomFirst.size());
      for (int y = 0; y < h; y++)
         std::memcpy(&rgba[(size_t)y * w * 4], &bottomFirst[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4 * sizeof(uint16_t));
      if (opaque)
         for (size_t i = 3; i < rgba.size(); i += 4)
            rgba[i] = 65535;
      return true;
   }


   // Bilinear rescale of straight-alpha RGBA8, weighting colour by alpha so a transparent
   // texel's hidden colour never bleeds into an edge (that is the dark-fringe bug in miniature).
   std::vector<unsigned char> ResizeRgba8(const unsigned char* src, int w, int h, int nw, int nh)
   {
      std::vector<unsigned char> out((size_t)nw * nh * 4);
      for (int y = 0; y < nh; y++)
      {
         const float fy = std::max(0.0f, ((float)y + 0.5f) * (float)h / (float)nh - 0.5f);
         const int y0 = std::min(h - 1, (int)fy), y1 = std::min(h - 1, y0 + 1);
         const float ty = fy - (float)y0;
         for (int x = 0; x < nw; x++)
         {
            const float fx = std::max(0.0f, ((float)x + 0.5f) * (float)w / (float)nw - 0.5f);
            const int x0 = std::min(w - 1, (int)fx), x1 = std::min(w - 1, x0 + 1);
            const float tx = fx - (float)x0;
            const unsigned char* px[4] = { src + ((size_t)y0 * w + x0) * 4, src + ((size_t)y0 * w + x1) * 4,
                                           src + ((size_t)y1 * w + x0) * 4, src + ((size_t)y1 * w + x1) * 4 };
            const float wt[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
            float a = 0, r = 0, g = 0, b = 0;
            for (int k = 0; k < 4; k++)
            {
               const float ak = (float)px[k][3] * wt[k];
               a += ak;
               r += (float)px[k][0] * ak;
               g += (float)px[k][1] * ak;
               b += (float)px[k][2] * ak;
            }
            unsigned char* d = &out[((size_t)y * nw + x) * 4];
            if (a > 0.0f)
            {
               d[0] = (unsigned char)std::lround(std::min(255.0f, r / a));
               d[1] = (unsigned char)std::lround(std::min(255.0f, g / a));
               d[2] = (unsigned char)std::lround(std::min(255.0f, b / a));
            }
            else
               d[0] = d[1] = d[2] = 0;
            d[3] = (unsigned char)std::lround(std::min(255.0f, a));
         }
      }
      return out;
   }


   // 16-bit RGBA PNG tagged sRGB. stb has no 16-bit writer, but its zlib encoder is reusable.
   extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int dataLen, int* outLen, int quality);

   std::vector<uint8_t> EncodePng16(int w, int h, const uint16_t* rgba, int level)
   {
      static uint32_t table[256];
      static bool tableReady = false;
      if (!tableReady)
      {
         for (uint32_t n = 0; n < 256; n++)
         {
            uint32_t c = n;
            for (int k = 0; k < 8; k++)
               c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[n] = c;
         }
         tableReady = true;
      }
      std::vector<uint8_t> raw((size_t)h * (1 + (size_t)w * 8));
      for (int y = 0; y < h; y++)
      {
         uint8_t* row = &raw[(size_t)y * (1 + (size_t)w * 8)];
         *row++ = 0; // filter: none
         const uint16_t* in = rgba + (size_t)y * w * 4;
         for (int i = 0; i < w * 4; i++)
         {
            *row++ = (uint8_t)(in[i] >> 8);
            *row++ = (uint8_t)(in[i] & 0xFF);
         }
      }
      int zlen = 0;
      unsigned char* z = stbi_zlib_compress(raw.data(), (int)raw.size(), &zlen, std::max(1, level));
      if (z == nullptr)
         return {};
      std::vector<uint8_t> png = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
      auto chunk = [&](const char* type, const uint8_t* data, size_t n)
      {
         const uint8_t len[4] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
         png.insert(png.end(), len, len + 4);
         const size_t at = png.size();
         png.insert(png.end(), type, type + 4);
         png.insert(png.end(), data, data + n);
         uint32_t c = 0xFFFFFFFFu;
         for (size_t i = at; i < png.size(); i++)
            c = table[(c ^ png[i]) & 0xFF] ^ (c >> 8);
         c ^= 0xFFFFFFFFu;
         const uint8_t crc[4] = { (uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
         png.insert(png.end(), crc, crc + 4);
      };
      const uint8_t ihdr[13] = { (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
                                 (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h, 16, 6, 0, 0, 0 };
      chunk("IHDR", ihdr, 13);
      const uint8_t srgb = 0;
      chunk("sRGB", &srgb, 1);
      chunk("IDAT", z, (size_t)zlen);
      chunk("IEND", nullptr, 0);
      std::free(z);
      return png;
   }


   void ExportPng(OutputNode* out, const std::string& path)
   {
      ExportImage(out, path);
   }

   const char* ImageFormatExtension(int format)
   {
      static const char* kExt[ImageWriteOptions::FormatCount] = { ".png", ".jpg", ".bmp", ".tga", ".tga", ".tif", ".exr", ".jp2", ".heic" };
      return kExt[std::clamp(format, 0, (int)ImageWriteOptions::FormatCount - 1)];
   }

   namespace
   {
      float SrgbToLinear(float v)
      {
         const float a = std::fabs(v);
         const float l = a <= 0.04045f ? a / 12.92f : std::pow((a + 0.055f) / 1.055f, 2.4f);
         return v < 0.0f ? -l : l;
      }

      // Top-row-first float RGBA of the node's first image output.
      bool ReadFloatRgba(INode* out, int& w, int& h, std::vector<float>& rgba)
      {
         w = out->GetOutputWidth();
         h = out->GetOutputHeight();
         const unsigned int tex = out->GetOutputTexture(0);
         if (w <= 0 || h <= 0 || tex == 0)
            return false;
         std::vector<float> bottomFirst((size_t)w * h * 4);
         GLint prevFbo = 0;
         glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
         GLuint fbo = 0;
         glGenFramebuffers(1, &fbo);
         glBindFramebuffer(GL_FRAMEBUFFER, fbo);
         glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
         glReadPixels(0, 0, w, h, GL_RGBA, GL_FLOAT, bottomFirst.data());
         glBindFramebuffer(GL_FRAMEBUFFER, prevFbo);
         glDeleteFramebuffers(1, &fbo);
         rgba.resize(bottomFirst.size());
         for (int y = 0; y < h; y++)
            std::memcpy(&rgba[(size_t)y * w * 4], &bottomFirst[(size_t)(h - 1 - y) * w * 4], (size_t)w * 4 * sizeof(float));
         return true;
      }

      bool WriteBytes(const std::string& path, const std::vector<uint8_t>& bytes)
      {
         FILE* f = bytes.empty() ? nullptr : AppPaths::OpenFile(path, "wb");
         if (f == nullptr)
            return false;
         const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
         std::fclose(f);
         return ok;
      }

      void Append(void* ctx, void* data, int size)
      {
         auto* bytes = static_cast<std::vector<uint8_t>*>(ctx);
         bytes->insert(bytes->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
      }
   }

   bool ExportImageAs(INode* out, const std::string& path, const ImageWriteOptions& o, std::string& outError)
   {
      int w = 0, h = 0;
      std::vector<float> px;
      if (!ReadFloatRgba(out, w, h, px))
      {
         outError = "no picture to save";
         return false;
      }
      const size_t n = (size_t)w * h;
      const int color = o.format == ImageWriteOptions::Jpeg && o.color == ImageWriteOptions::Rgba ? ImageWriteOptions::Rgb : o.color;
      const int ch = color == ImageWriteOptions::Bw ? 1 : color == ImageWriteOptions::Rgb ? 3 : 4;
      // The picture's pixels in `ch` channels, as displayed (sRGB) or linear.
      auto channels = [&](bool linear)
      {
         std::vector<float> v(n * ch);
         for (size_t i = 0; i < n; i++)
         {
            float c[4] = { px[i * 4], px[i * 4 + 1], px[i * 4 + 2], px[i * 4 + 3] };
            if (linear)
               for (int k = 0; k < 3; k++)
                  c[k] = SrgbToLinear(c[k]);
            if (ch == 1)
               v[i] = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; // Rec.709 luma, as Blender's BW
            else
               for (int k = 0; k < ch; k++)
                  v[i * ch + k] = c[k];
         }
         return v;
      };
      auto to8 = [&](const std::vector<float>& v)
      {
         std::vector<uint8_t> b(v.size());
         for (size_t i = 0; i < v.size(); i++)
            b[i] = (uint8_t)std::lround(std::clamp(v[i], 0.0f, 1.0f) * 255.0f);
         return b;
      };
      auto to16 = [&](const std::vector<float>& v)
      {
         std::vector<uint16_t> b(v.size());
         for (size_t i = 0; i < v.size(); i++)
            b[i] = (uint16_t)std::lround(std::clamp(v[i], 0.0f, 1.0f) * 65535.0f);
         return b;
      };

      std::vector<uint8_t> bytes;
      switch (o.format)
      {
         case ImageWriteOptions::Png:
         {
            if (o.depth == 1)
            {
               // EncodePng16 takes RGBA: grey and RGB are written as opaque RGBA.
               std::vector<float> v = channels(false), rgba(n * 4, 1.0f);
               for (size_t i = 0; i < n; i++)
                  for (int k = 0; k < 4; k++)
                     rgba[i * 4 + k] = k < 3 ? v[i * ch + (ch == 1 ? 0 : k)] : (ch == 4 ? v[i * 4 + 3] : 1.0f);
               const std::vector<uint16_t> b = to16(rgba);
               bytes = EncodePng16(w, h, b.data(), 1 + o.compression * 8 / 100);
            }
            else
            {
               const std::vector<uint8_t> b = to8(channels(false));
               const int keep = stbi_write_png_compression_level;
               stbi_write_png_compression_level = 1 + o.compression * 8 / 100;
               stbi_write_png_to_func(Append, &bytes, w, h, ch, b.data(), w * ch);
               stbi_write_png_compression_level = keep;
            }
            if (!bytes.empty())
               bytes = ContactSheet::TagSrgb(Provenance::StampPng(bytes.data(), bytes.size()));
            break;
         }
         case ImageWriteOptions::Jpeg:
         {
            const std::vector<uint8_t> b = to8(channels(false));
            stbi_write_jpg_to_func(Append, &bytes, w, h, ch, b.data(), std::clamp(o.quality, 1, 100));
            if (!bytes.empty())
               bytes = Provenance::StampJpeg(bytes.data(), bytes.size());
            break;
         }
         case ImageWriteOptions::Bmp:
         {
            const std::vector<uint8_t> b = to8(channels(false));
            stbi_write_bmp_to_func(Append, &bytes, w, h, ch, b.data());
            break;
         }
         case ImageWriteOptions::Targa:
         case ImageWriteOptions::TargaRaw:
         {
            const std::vector<uint8_t> b = to8(channels(false));
            const int keep = stbi_write_tga_with_rle;
            stbi_write_tga_with_rle = o.format == ImageWriteOptions::Targa ? 1 : 0;
            stbi_write_tga_to_func(Append, &bytes, w, h, ch, b.data());
            stbi_write_tga_with_rle = keep;
            break;
         }
         case ImageWriteOptions::OpenExr:
         {
            const bool linear = !o.overrideColor || o.space == 0;
            const std::vector<float> v = channels(linear);
            // EXR stores channels by name in alphabetical order (A, B, G, R).
            static const char* kRgba[4] = { "R", "G", "B", "A" };
            std::vector<int> order;
            if (ch == 1)
               order = { 0 };
            else
               order = ch == 4 ? std::vector<int>{ 3, 2, 1, 0 } : std::vector<int>{ 2, 1, 0 };
            std::vector<std::vector<float>> planes(order.size(), std::vector<float>(n));
            for (size_t c = 0; c < order.size(); c++)
               for (size_t i = 0; i < n; i++)
                  planes[c][i] = v[i * ch + order[c]];
            std::vector<float*> ptrs;
            for (auto& p : planes)
               ptrs.push_back(p.data());
            EXRHeader header;
            InitEXRHeader(&header);
            EXRImage image;
            InitEXRImage(&image);
            image.num_channels = (int)planes.size();
            image.images = reinterpret_cast<unsigned char**>(ptrs.data());
            image.width = w;
            image.height = h;
            std::vector<EXRChannelInfo> info(planes.size());
            for (size_t c = 0; c < planes.size(); c++)
            {
               const char* name = ch == 1 ? "Y" : kRgba[order[c]];
               std::snprintf(info[c].name, sizeof(info[c].name), "%s", name);
            }
            std::vector<int> inType(planes.size(), TINYEXR_PIXELTYPE_FLOAT);
            std::vector<int> outType(planes.size(), o.depth == 1 ? TINYEXR_PIXELTYPE_FLOAT : TINYEXR_PIXELTYPE_HALF);
            header.num_channels = (int)planes.size();
            header.channels = info.data();
            header.pixel_types = inType.data();
            header.requested_pixel_types = outType.data();
            static const int kCodec[5] = { TINYEXR_COMPRESSIONTYPE_NONE, TINYEXR_COMPRESSIONTYPE_RLE,
                                           TINYEXR_COMPRESSIONTYPE_ZIPS, TINYEXR_COMPRESSIONTYPE_ZIP,
                                           TINYEXR_COMPRESSIONTYPE_PIZ };
            header.compression_type = kCodec[std::clamp(o.exrCodec, 0, 4)];
            const char* err = nullptr;
            const int ret = SaveEXRImageToFile(&image, &header, path.c_str(), &err);
            if (ret != TINYEXR_SUCCESS)
            {
               outError = err ? err : "OpenEXR write failed";
               FreeEXRErrorMessage(err);
               return false;
            }
            return true;
         }
         default:
         {
            const int kind = o.format == ImageWriteOptions::Tiff ? 0 : o.format == ImageWriteOptions::Jpeg2000 ? 1 : 2;
            const bool deep = kind == 0 && o.depth == 1;
            static const int kTiff[4] = { 1, 8, 5, 32773 };
            const std::vector<float> v = channels(false);
            if (deep)
            {
               const std::vector<uint16_t> b = to16(v);
               return Platform::WriteImageWithOs(path, kind, w, h, ch, 16, b.data(), o.quality / 100.0f,
                                                 kTiff[std::clamp(o.tiffCodec, 0, 3)], outError);
            }
            const std::vector<uint8_t> b = to8(v);
            return Platform::WriteImageWithOs(path, kind, w, h, ch, 8, b.data(), o.quality / 100.0f,
                                              kTiff[std::clamp(o.tiffCodec, 0, 3)], outError);
         }
      }
      if (!WriteBytes(path, bytes))
      {
         outError = "could not write the file";
         return false;
      }
      return true;
   }
}
