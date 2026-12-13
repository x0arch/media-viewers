#include "image-metadata.h"

#include <exiv2/exiv2.hpp>
#include <cstdint>
#include <mutex>
#include <stdexcept>

extern "C" gboolean
image_preserve_metadata(const char *source_path, char **buffer, gsize *length,
                        int width, int height, GError **error)
{
    try {
        // Exiv2's XMP parser has process-wide state. Crop work runs off-thread.
        static std::mutex metadata_mutex;
        const std::lock_guard<std::mutex> guard(metadata_mutex);
        static const bool xmp_ready = Exiv2::XmpParser::initialize();
        if (!xmp_ready)
            throw std::runtime_error("failed to initialize XMP");
        auto source = Exiv2::ImageFactory::open(source_path);
        source->readMetadata();
        auto output = Exiv2::ImageFactory::open(
            reinterpret_cast<const Exiv2::byte *>(*buffer), *length);
        output->readMetadata();

        auto exif = source->exifData();
        if (!exif.empty()) {
            // The saved pixels are already oriented. A stale embedded preview
            // would show the uncropped photo, so discard it and its offsets.
            Exiv2::ExifThumb(exif).erase();
            exif["Exif.Image.Orientation"] = uint16_t{1};
            exif["Exif.Image.ImageWidth"] = static_cast<uint32_t>(width);
            exif["Exif.Image.ImageLength"] = static_cast<uint32_t>(height);
            exif["Exif.Photo.PixelXDimension"] = static_cast<uint32_t>(width);
            exif["Exif.Photo.PixelYDimension"] = static_cast<uint32_t>(height);
        }
        output->setExifData(exif);
        output->setIptcData(source->iptcData());
        auto xmp = source->xmpData();
        const struct { const char *key; int value; } dimensions[] = {
            {"Xmp.tiff.Orientation", 1},
            {"Xmp.tiff.ImageWidth", width},
            {"Xmp.tiff.ImageLength", height},
            {"Xmp.exif.PixelXDimension", width},
            {"Xmp.exif.PixelYDimension", height},
        };
        for (const auto &item : dimensions) {
            auto entry = xmp.findKey(Exiv2::XmpKey(item.key));
            if (entry != xmp.end())
                *entry = std::to_string(item.value);
        }
        output->setXmpData(xmp);
        if (!source->comment().empty())
            output->setComment(source->comment());
        if (source->iccProfileDefined()) {
#if EXIV2_TEST_VERSION(0, 28, 0)
            const auto &profile = source->iccProfile();
            output->setIccProfile(Exiv2::DataBuf(profile.c_data(), profile.size()));
#else
            const auto *profile = source->iccProfile();
            if (profile && profile->pData_ && profile->size_ > 0) {
                Exiv2::DataBuf copy(profile->pData_, profile->size_);
                output->setIccProfile(copy);
            }
#endif
        }
        output->writeMetadata();
        auto &io = output->io();
        const gsize size = io.size();
        const auto *bytes = io.mmap();
        if (!bytes || !size)
            throw std::runtime_error("empty metadata serialization result");
        auto *updated = static_cast<char *>(g_memdup2(bytes, size));
        io.munmap();
        g_free(*buffer);
        *buffer = updated;
        *length = size;
        return TRUE;
    } catch (const std::exception &exception) {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "Failed to preserve metadata; original file preserved: %s",
                    exception.what());
        return FALSE;
    }
}
