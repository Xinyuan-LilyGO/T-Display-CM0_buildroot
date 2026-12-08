#include "camera_libcamera.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <libcamera/control_ids.h>
#include <libcamera/formats.h>
#include <libcamera/framebuffer_allocator.h>
#include <libcamera/libcamera.h>
#include <libcamera/property_ids.h>

namespace {

constexpr unsigned int kPreviewWidth = 1920;
constexpr unsigned int kPreviewHeight = 1080;
constexpr unsigned int kBufferCount = 4;

static bool camera_debug_enabled()
{
    const char * value = std::getenv("CAMERA_DEBUG");
    return value != nullptr && value[0] != 0 && std::strcmp(value, "0") != 0;
}

struct MappedBuffer {
    libcamera::FrameBuffer * buffer = nullptr;
    void * mapping = MAP_FAILED;
    size_t mapping_length = 0;
    const uint8_t * data = nullptr;
    size_t data_length = 0;
};

static const libcamera::PixelFormat * choose_rgb_format(
    const libcamera::StreamFormats & stream_formats)
{
    const std::vector<libcamera::PixelFormat> formats = stream_formats.pixelformats();
    for(const libcamera::PixelFormat & format : formats) {
        if(format == libcamera::formats::RGB888) return &libcamera::formats::RGB888;
    }
    for(const libcamera::PixelFormat & format : formats) {
        if(format == libcamera::formats::BGR888) return &libcamera::formats::BGR888;
    }
    return nullptr;
}

static void frame_pixel(const camera_frame_t * frame, uint32_t x, uint32_t y,
                        uint8_t * red, uint8_t * green, uint8_t * blue)
{
    if(x >= frame->width) x = frame->width - 1;
    if(y >= frame->height) y = frame->height - 1;

    const size_t stride = frame->bytes_per_line != 0 ? frame->bytes_per_line :
                          static_cast<size_t>(frame->width) * 3U;
    const size_t offset = static_cast<size_t>(y) * stride +
                          static_cast<size_t>(x) * 3U;
    if(offset + 2 >= frame->data_size) {
        *red = *green = *blue = 0;
        return;
    }

    const uint8_t * pixel = frame->data + offset;
    /* libcamera RGB names follow DRM component order. On little-endian Linux,
     * RGB888 maps to V4L2 BGR24 and BGR888 maps to V4L2 RGB24. */
    if(frame->pixel_format == CAMERA_PIXEL_RGB888) {
        *red = pixel[2];
        *green = pixel[1];
        *blue = pixel[0];
    }
    else {
        *red = pixel[0];
        *green = pixel[1];
        *blue = pixel[2];
    }
}

static void write_u16_le(uint8_t * output, uint16_t value)
{
    output[0] = static_cast<uint8_t>(value & 0xff);
    output[1] = static_cast<uint8_t>(value >> 8);
}

static void write_u32_le(uint8_t * output, uint32_t value)
{
    output[0] = static_cast<uint8_t>(value & 0xff);
    output[1] = static_cast<uint8_t>((value >> 8) & 0xff);
    output[2] = static_cast<uint8_t>((value >> 16) & 0xff);
    output[3] = static_cast<uint8_t>((value >> 24) & 0xff);
}

} // namespace

struct camera_libcamera {
    libcamera::CameraManager manager;
    std::shared_ptr<libcamera::Camera> device;
    std::unique_ptr<libcamera::CameraConfiguration> configuration;
    std::unique_ptr<libcamera::FrameBufferAllocator> allocator;
    libcamera::Stream * stream = nullptr;
    std::vector<std::unique_ptr<libcamera::Request>> requests;
    std::vector<MappedBuffer> mapped_buffers;

    std::mutex frame_mutex;
    std::vector<uint8_t> latest_frame;
    std::vector<uint8_t> readable_frame;
    uint64_t latest_sequence = 0;
    uint64_t delivered_sequence = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    camera_pixel_format_t pixel_format = CAMERA_PIXEL_RGB888;

    std::string camera_id;
    std::string model;
    std::string error;
    int camera_index = -1;
    bool manager_started = false;
    bool acquired = false;
    bool started = false;
    bool autofocus = false;
    bool continuous_autofocus = false;
    bool autofocus_trigger = false;
    bool manual_focus = false;
    float focus_min = 0.0f;
    float focus_max = 0.0f;
    std::atomic<bool> stopping{false};
    std::atomic<bool> stream_failed{false};
    std::atomic<int> focus_command{0};
    std::atomic<float> requested_focus_position{0.0f};
    std::atomic<bool> focus_position_pending{false};

    camera_libcamera()
    {
        const int result = manager.start();
        if(result == 0) {
            manager_started = true;
        }
        else {
            error = "Could not start libcamera manager";
        }
    }

    ~camera_libcamera()
    {
        close_camera();
        if(manager_started) manager.stop();
    }

    const MappedBuffer * find_mapping(libcamera::FrameBuffer * buffer) const
    {
        for(const MappedBuffer & mapping : mapped_buffers) {
            if(mapping.buffer == buffer) return &mapping;
        }
        return nullptr;
    }

    bool supports(const libcamera::ControlId * control) const
    {
        return device && device->controls().find(control) != device->controls().end();
    }

    void apply_focus_command(libcamera::Request * request)
    {
        const int command = focus_command.exchange(0);
        const bool manual_pending = focus_position_pending.exchange(false);

        if(manual_pending && manual_focus) {
            const float position = requested_focus_position.load();
            request->controls().set(libcamera::controls::AfMode,
                                    libcamera::controls::AfModeManual);
            request->controls().set(libcamera::controls::LensPosition,
                                    position);
            if(camera_debug_enabled())
                std::fprintf(stderr, "[camera] LensPosition request: %.3f\n", position);
            return;
        }

        if(!autofocus || command == 0) return;

        if(command == 1 && autofocus_trigger) {
            request->controls().set(libcamera::controls::AfMode,
                                    libcamera::controls::AfModeAuto);
            request->controls().set(libcamera::controls::AfTrigger,
                                    libcamera::controls::AfTriggerStart);
        }
    }

    void request_complete(libcamera::Request * request)
    {
        if(request->status() == libcamera::Request::RequestCancelled || stopping.load()) {
            return;
        }

        const libcamera::Request::BufferMap & buffers = request->buffers();
        const auto buffer_it = buffers.find(stream);
        if(buffer_it != buffers.end()) {
            libcamera::FrameBuffer * buffer = buffer_it->second;
            const MappedBuffer * mapping = find_mapping(buffer);
            if(mapping != nullptr) {
                size_t bytes_used = mapping->data_length;
                const auto planes = buffer->metadata().planes();
                if(!planes.empty() && planes[0].bytesused != 0) {
                    bytes_used = std::min(bytes_used,
                                          static_cast<size_t>(planes[0].bytesused));
                }

                std::lock_guard<std::mutex> lock(frame_mutex);
                latest_frame.assign(mapping->data, mapping->data + bytes_used);
                latest_sequence = buffer->metadata().sequence;
            }
        }

        request->reuse(libcamera::Request::ReuseBuffers);
        apply_focus_command(request);
        if(!stopping.load() && device->queueRequest(request) < 0) {
            stream_failed.store(true);
        }
    }

    void unmap_buffers()
    {
        for(MappedBuffer & mapping : mapped_buffers) {
            if(mapping.mapping != MAP_FAILED) {
                munmap(mapping.mapping, mapping.mapping_length);
                mapping.mapping = MAP_FAILED;
            }
        }
        mapped_buffers.clear();
    }

    void close_camera()
    {
        stopping.store(true);
        if(device && started) {
            device->stop();
            started = false;
        }
        if(device) device->requestCompleted.disconnect(this);

        requests.clear();
        unmap_buffers();
        allocator.reset();
        configuration.reset();
        stream = nullptr;

        if(device && acquired) device->release();
        acquired = false;
        device.reset();

        {
            std::lock_guard<std::mutex> lock(frame_mutex);
            latest_frame.clear();
            readable_frame.clear();
            latest_sequence = 0;
            delivered_sequence = 0;
        }
        width = height = stride = 0;
        camera_id.clear();
        model.clear();
        camera_index = -1;
        autofocus = false;
        continuous_autofocus = false;
        autofocus_trigger = false;
        manual_focus = false;
        focus_min = 0.0f;
        focus_max = 0.0f;
        focus_command.store(0);
        requested_focus_position.store(0.0f);
        focus_position_pending.store(false);
        stream_failed.store(false);
    }

    int map_buffer(libcamera::FrameBuffer * buffer)
    {
        if(buffer->planes().empty()) {
            error = "libcamera returned an empty frame buffer";
            return -1;
        }

        const libcamera::FrameBuffer::Plane & plane = buffer->planes()[0];
        const size_t mapping_length = static_cast<size_t>(plane.offset) + plane.length;
        void * mapping = mmap(nullptr, mapping_length, PROT_READ, MAP_SHARED,
                              plane.fd.get(), 0);
        if(mapping == MAP_FAILED) {
            error = std::string("Could not map libcamera buffer: ") + strerror(errno);
            return -1;
        }

        MappedBuffer mapped;
        mapped.buffer = buffer;
        mapped.mapping = mapping;
        mapped.mapping_length = mapping_length;
        mapped.data = static_cast<const uint8_t *>(mapping) + plane.offset;
        mapped.data_length = plane.length;
        mapped_buffers.push_back(mapped);
        return 0;
    }

    int open_index(int index)
    {
        if(!manager_started) return -1;
        close_camera();

        const std::vector<std::shared_ptr<libcamera::Camera>> cameras = manager.cameras();
        if(index < 0 || static_cast<size_t>(index) >= cameras.size()) {
            error = "No libcamera camera found";
            return -1;
        }

        device = cameras[static_cast<size_t>(index)];
        if(device->acquire() < 0) {
            error = "Could not acquire libcamera camera";
            device.reset();
            return -1;
        }
        acquired = true;
        camera_index = index;
        camera_id = device->id();
        const auto camera_model = device->properties().get(libcamera::properties::Model);
        model = camera_model ? *camera_model : "Camera";

        configuration = device->generateConfiguration({libcamera::StreamRole::Viewfinder});
        if(!configuration || configuration->empty()) {
            error = "Could not create libcamera viewfinder configuration";
            close_camera();
            return -1;
        }

        libcamera::StreamConfiguration & stream_config = configuration->at(0);
        const libcamera::PixelFormat * rgb_format = choose_rgb_format(stream_config.formats());
        if(rgb_format == nullptr) {
            error = "Camera pipeline does not offer an RGB preview format";
            close_camera();
            return -1;
        }
        stream_config.pixelFormat = *rgb_format;
        stream_config.size.width = kPreviewWidth;
        stream_config.size.height = kPreviewHeight;
        stream_config.bufferCount = kBufferCount;

        const libcamera::CameraConfiguration::Status validation = configuration->validate();
        if(validation == libcamera::CameraConfiguration::Invalid ||
           (stream_config.pixelFormat != libcamera::formats::RGB888 &&
            stream_config.pixelFormat != libcamera::formats::BGR888)) {
            error = "libcamera could not validate an RGB preview configuration";
            close_camera();
            return -1;
        }
        if(device->configure(configuration.get()) < 0) {
            error = "Could not configure libcamera camera";
            close_camera();
            return -1;
        }

        width = stream_config.size.width;
        height = stream_config.size.height;
        stride = stream_config.stride;
        pixel_format = stream_config.pixelFormat == libcamera::formats::RGB888 ?
                       CAMERA_PIXEL_RGB888 : CAMERA_PIXEL_BGR888;
        stream = stream_config.stream();

        const auto af_mode = device->controls().find(&libcamera::controls::AfMode);
        if(af_mode != device->controls().end()) {
            const int32_t maximum_mode = af_mode->second.max().get<int32_t>();
            autofocus = maximum_mode >= libcamera::controls::AfModeAuto;
            continuous_autofocus =
                maximum_mode >= libcamera::controls::AfModeContinuous;
        }
        autofocus_trigger = autofocus &&
                            supports(&libcamera::controls::AfTrigger);
        const auto lens_position = device->controls().find(
            &libcamera::controls::LensPosition);
        if(lens_position != device->controls().end()) {
            focus_min = lens_position->second.min().get<float>();
            focus_max = lens_position->second.max().get<float>();
            manual_focus = autofocus && focus_max > focus_min;
            requested_focus_position.store(focus_min);
        }

        allocator = std::make_unique<libcamera::FrameBufferAllocator>(device);
        if(allocator->allocate(stream) < 0) {
            error = "Could not allocate libcamera frame buffers";
            close_camera();
            return -1;
        }

        for(const std::unique_ptr<libcamera::FrameBuffer> & buffer :
            allocator->buffers(stream)) {
            if(map_buffer(buffer.get()) != 0) {
                close_camera();
                return -1;
            }
            std::unique_ptr<libcamera::Request> request = device->createRequest();
            if(!request || request->addBuffer(stream, buffer.get()) < 0) {
                error = "Could not create libcamera capture request";
                close_camera();
                return -1;
            }
            requests.push_back(std::move(request));
        }

        device->requestCompleted.connect(this, &camera_libcamera::request_complete);
        libcamera::ControlList start_controls(device->controls());
        if(continuous_autofocus) {
            start_controls.set(libcamera::controls::AfMode,
                               libcamera::controls::AfModeContinuous);
        }
        else if(autofocus) {
            start_controls.set(libcamera::controls::AfMode,
                               libcamera::controls::AfModeAuto);
        }

        stopping.store(false);
        if(device->start(&start_controls) < 0) {
            error = "Could not start libcamera camera";
            close_camera();
            return -1;
        }
        started = true;

        for(const std::unique_ptr<libcamera::Request> & request : requests) {
            if(device->queueRequest(request.get()) < 0) {
                error = "Could not queue libcamera capture request";
                close_camera();
                return -1;
            }
        }

        error.clear();
        return 0;
    }
};

extern "C" {

camera_libcamera_t * camera_libcamera_create(void)
{
    return new(std::nothrow) camera_libcamera_t();
}

void camera_libcamera_destroy(camera_libcamera_t * camera)
{
    delete camera;
}

int camera_libcamera_open(camera_libcamera_t * camera,
                          const char * preferred_camera_id)
{
    if(camera == nullptr || !camera->manager_started) return -1;
    const std::vector<std::shared_ptr<libcamera::Camera>> cameras =
        camera->manager.cameras();
    if(cameras.empty()) {
        camera->error = "No libcamera camera found";
        return -1;
    }

    if(preferred_camera_id != nullptr && preferred_camera_id[0] != '\0') {
        for(size_t i = 0; i < cameras.size(); ++i) {
            if(cameras[i]->id() == preferred_camera_id ||
               cameras[i]->id().find(preferred_camera_id) != std::string::npos) {
                return camera->open_index(static_cast<int>(i));
            }
        }
    }

    for(size_t i = 0; i < cameras.size(); ++i) {
        const auto model = cameras[i]->properties().get(libcamera::properties::Model);
        if(model && model->find("imx219") != std::string::npos) {
            return camera->open_index(static_cast<int>(i));
        }
    }
    return camera->open_index(0);
}

int camera_libcamera_open_next(camera_libcamera_t * camera)
{
    if(camera == nullptr || !camera->manager_started) return -1;
    const size_t count = camera->manager.cameras().size();
    if(count == 0) {
        camera->error = "No libcamera camera found";
        return -1;
    }
    const int previous = camera->camera_index;
    const int next = previous < 0 ? 0 : (previous + 1) % static_cast<int>(count);
    return camera->open_index(next);
}

void camera_libcamera_close(camera_libcamera_t * camera)
{
    if(camera != nullptr) camera->close_camera();
}

int camera_libcamera_read(camera_libcamera_t * camera, camera_frame_t * frame)
{
    if(camera == nullptr || frame == nullptr || !camera->started) return -1;
    if(camera->stream_failed.load()) {
        camera->error = "libcamera capture queue stopped";
        return -1;
    }

    std::lock_guard<std::mutex> lock(camera->frame_mutex);
    if(camera->latest_frame.empty() ||
       camera->latest_sequence == camera->delivered_sequence) return 0;

    camera->readable_frame = camera->latest_frame;
    camera->delivered_sequence = camera->latest_sequence;
    frame->data = camera->readable_frame.data();
    frame->data_size = camera->readable_frame.size();
    frame->width = camera->width;
    frame->height = camera->height;
    frame->bytes_per_line = camera->stride;
    frame->pixel_format = camera->pixel_format;
    frame->sequence = camera->delivered_sequence;
    return 1;
}

int camera_libcamera_trigger_focus(camera_libcamera_t * camera)
{
    if(camera == nullptr || !camera->started || !camera->autofocus) return -1;
    if(!camera->autofocus_trigger) return 1;
    camera->focus_command.store(1);
    return 0;
}

int camera_libcamera_set_focus_position(camera_libcamera_t * camera, float position)
{
    if(camera == nullptr || !camera->started || !camera->manual_focus) return -1;
    if(position < camera->focus_min) position = camera->focus_min;
    if(position > camera->focus_max) position = camera->focus_max;
    camera->requested_focus_position.store(position);
    camera->focus_position_pending.store(true);
    if(camera_debug_enabled())
        std::fprintf(stderr, "[camera] LensPosition queued: %.3f\n", position);
    return 0;
}

int camera_libcamera_has_manual_focus(const camera_libcamera_t * camera)
{
    return camera != nullptr && camera->manual_focus ? 1 : 0;
}

float camera_libcamera_focus_min(const camera_libcamera_t * camera)
{
    return camera != nullptr ? camera->focus_min : 0.0f;
}

float camera_libcamera_focus_max(const camera_libcamera_t * camera)
{
    return camera != nullptr ? camera->focus_max : 0.0f;
}

void camera_frame_render_xrgb8888(const camera_frame_t * frame,
                                  uint32_t * destination,
                                  uint32_t destination_width,
                                  uint32_t destination_height)
{
    if(frame == nullptr || destination == nullptr || frame->width == 0 ||
       frame->height == 0 || destination_width == 0 || destination_height == 0) return;

    const bool rotate_clockwise_270 = destination_height > destination_width &&
                           frame->width > frame->height;
    const uint32_t source_width = rotate_clockwise_270 ? frame->height : frame->width;
    const uint32_t source_height = rotate_clockwise_270 ? frame->width : frame->height;
    uint32_t render_width;
    uint32_t render_height;
    uint32_t offset_x;
    uint32_t offset_y;

    /*
     * Fit the complete camera frame inside the preview area. This preserves
     * the camera aspect ratio and uses black bars instead of cropping.
     */
    if(static_cast<uint64_t>(source_width) * destination_height >
       static_cast<uint64_t>(destination_width) * source_height) {
        render_width = destination_width;
        render_height = static_cast<uint32_t>(
            static_cast<uint64_t>(source_height) * destination_width /
            source_width);
    }
    else {
        render_height = destination_height;
        render_width = static_cast<uint32_t>(
            static_cast<uint64_t>(source_width) * destination_height /
            source_height);
    }

    if(render_width == 0) render_width = 1;
    if(render_height == 0) render_height = 1;
    offset_x = (destination_width - render_width) / 2;
    offset_y = (destination_height - render_height) / 2;

    std::fill(destination,
              destination + static_cast<size_t>(destination_width) * destination_height,
              0xff000000U);

    const uint64_t source_x_step = (static_cast<uint64_t>(source_width) << 32) /
                                   render_width;
    const uint64_t source_y_step = (static_cast<uint64_t>(source_height) << 32) /
                                   render_height;
    uint64_t source_y_position = 0;
    for(uint32_t y = 0; y < render_height; ++y) {
        const uint32_t oriented_y = static_cast<uint32_t>(source_y_position >> 32);
        uint64_t source_x_position = 0;
        for(uint32_t x = 0; x < render_width; ++x) {
            const uint32_t oriented_x = static_cast<uint32_t>(source_x_position >> 32);
            const uint32_t source_x = rotate_clockwise_270 ?
                                      frame->width - 1U - oriented_y :
                                      oriented_x;
            const uint32_t source_y = rotate_clockwise_270 ? oriented_x : oriented_y;
            uint8_t red, green, blue;
            frame_pixel(frame, source_x, source_y, &red, &green, &blue);
            destination[static_cast<size_t>(offset_y + y) * destination_width +
                        offset_x + x] =
                0xff000000U | (static_cast<uint32_t>(red) << 16) |
                (static_cast<uint32_t>(green) << 8) | blue;
            source_x_position += source_x_step;
        }
        source_y_position += source_y_step;
    }
}

int camera_frame_save_bmp(const camera_frame_t * frame,
                          char * saved_path, size_t saved_path_size)
{
    char pictures[384];
    char directory[448];
    char timestamp[32];
    const char * home;
    struct tm local_time;
    time_t now;
    FILE * file;
    uint8_t header[54] = {0};

    if(frame == nullptr || frame->data == nullptr || saved_path == nullptr ||
       saved_path_size == 0) return -1;

    home = getenv("HOME");
    if(home == nullptr || home[0] == '\0') home = "/tmp";
    snprintf(pictures, sizeof(pictures), "%s/Pictures", home);
    snprintf(directory, sizeof(directory), "%s/Camera", pictures);
    if(mkdir(pictures, 0755) != 0 && errno != EEXIST) return -1;
    if(mkdir(directory, 0755) != 0 && errno != EEXIST) return -1;

    now = time(nullptr);
    localtime_r(&now, &local_time);
    strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", &local_time);
    snprintf(saved_path, saved_path_size, "%s/IMG_%s_%06llu.bmp", directory,
             timestamp, static_cast<unsigned long long>(frame->sequence % 1000000U));

    const uint32_t row_size = (frame->width * 3U + 3U) & ~3U;
    const uint32_t image_size = row_size * frame->height;
    header[0] = 'B';
    header[1] = 'M';
    write_u32_le(header + 2, 54U + image_size);
    write_u32_le(header + 10, 54U);
    write_u32_le(header + 14, 40U);
    write_u32_le(header + 18, frame->width);
    write_u32_le(header + 22, frame->height);
    write_u16_le(header + 26, 1U);
    write_u16_le(header + 28, 24U);
    write_u32_le(header + 34, image_size);

    file = fopen(saved_path, "wb");
    if(file == nullptr) return -1;
    if(fwrite(header, sizeof(header), 1, file) != 1) {
        fclose(file);
        return -1;
    }

    std::vector<uint8_t> row_buffer(row_size, 0);
    for(uint32_t row = 0; row < frame->height; ++row) {
        const uint32_t y = frame->height - row - 1;
        for(uint32_t x = 0; x < frame->width; ++x) {
            uint8_t red, green, blue;
            frame_pixel(frame, x, y, &red, &green, &blue);
            row_buffer[x * 3U] = blue;
            row_buffer[x * 3U + 1U] = green;
            row_buffer[x * 3U + 2U] = red;
        }
        if(fwrite(row_buffer.data(), row_size, 1, file) != 1) {
            fclose(file);
            return -1;
        }
    }

    return fclose(file) == 0 ? 0 : -1;
}

const char * camera_libcamera_id(const camera_libcamera_t * camera)
{
    return camera != nullptr && !camera->camera_id.empty() ?
           camera->camera_id.c_str() : nullptr;
}

const char * camera_libcamera_model(const camera_libcamera_t * camera)
{
    return camera != nullptr && !camera->model.empty() ? camera->model.c_str() : nullptr;
}

const char * camera_libcamera_error(const camera_libcamera_t * camera)
{
    return camera != nullptr && !camera->error.empty() ? camera->error.c_str() : nullptr;
}

uint32_t camera_libcamera_width(const camera_libcamera_t * camera)
{
    return camera != nullptr ? camera->width : 0;
}

uint32_t camera_libcamera_height(const camera_libcamera_t * camera)
{
    return camera != nullptr ? camera->height : 0;
}

int camera_libcamera_index(const camera_libcamera_t * camera)
{
    return camera != nullptr ? camera->camera_index : -1;
}

int camera_libcamera_has_autofocus(const camera_libcamera_t * camera)
{
    return camera != nullptr && camera->autofocus ? 1 : 0;
}

} // extern "C"
