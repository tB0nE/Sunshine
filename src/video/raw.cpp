#include "src/video/raw.h"

#include "src/config.h"
#include "src/logging.h"

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

using namespace std::literals;

namespace video {
  raw_encode_session_t::raw_encode_session_t(int width, int height):
      frame_width {width}, frame_height {height} {
    y_size = static_cast<std::size_t>(width) * height;
    uv_size = static_cast<std::size_t>(width) * (height / 2);
    nv12_data.resize(sizeof(raw_frame_header_t) + y_size + uv_size);
  }

  int raw_encode_session_t::convert(platf::img_t &img) {
    if (!sws_initialized) {
      sws_input_frame.reset(av_frame_alloc());
      sws_input_frame->width = img.width;
      sws_input_frame->height = img.height;
      sws_input_frame->format = AV_PIX_FMT_BGR0;

      sws_output_frame.reset(av_frame_alloc());
      sws_output_frame->width = frame_width;
      sws_output_frame->height = frame_height;
      sws_output_frame->format = AV_PIX_FMT_NV12;
      if (av_frame_get_buffer(sws_output_frame.get(), 0) < 0) {
        BOOST_LOG(error) << "raw: failed to allocate NV12 output frame"sv;
        return -1;
      }

      sws.reset(sws_alloc_context());
      if (!sws) {
        BOOST_LOG(error) << "raw: failed to allocate SwsContext"sv;
        return -1;
      }

      AVDictionary *options {nullptr};
      av_dict_set_int(&options, "srcw", img.width, 0);
      av_dict_set_int(&options, "srch", img.height, 0);
      av_dict_set_int(&options, "src_format", AV_PIX_FMT_BGR0, 0);
      av_dict_set_int(&options, "dstw", frame_width, 0);
      av_dict_set_int(&options, "dsth", frame_height, 0);
      av_dict_set_int(&options, "dst_format", AV_PIX_FMT_NV12, 0);
      av_dict_set_int(&options, "sws_flags", SWS_LANCZOS | SWS_ACCURATE_RND, 0);
      av_dict_set_int(&options, "threads", config::video.min_threads, 0);

      auto status = av_opt_set_dict(sws.get(), &options);
      av_dict_free(&options);
      if (status < 0) {
        char string[AV_ERROR_MAX_STRING_SIZE];
        BOOST_LOG(error) << "raw: failed to set SWS options: "sv << av_make_error_string(string, AV_ERROR_MAX_STRING_SIZE, status);
        return -1;
      }

      status = sws_init_context(sws.get(), nullptr, nullptr);
      if (status < 0) {
        char string[AV_ERROR_MAX_STRING_SIZE];
        BOOST_LOG(error) << "raw: failed to initialize SWS: "sv << av_make_error_string(string, AV_ERROR_MAX_STRING_SIZE, status);
        return -1;
      }

      sws_initialized = true;
    }

    sws_input_frame->data[0] = img.data;
    sws_input_frame->linesize[0] = img.row_pitch;

    auto status = sws_scale_frame(sws.get(), sws_output_frame.get(), sws_input_frame.get());
    if (status < 0) {
      char string[AV_ERROR_MAX_STRING_SIZE];
      BOOST_LOG(error) << "raw: sws_scale_frame failed: "sv << av_make_error_string(string, AV_ERROR_MAX_STRING_SIZE, status);
      return -1;
    }

    auto *dst = nv12_data.data() + sizeof(raw_frame_header_t);
    auto *y_data = sws_output_frame->data[0];
    auto y_linesize = sws_output_frame->linesize[0];
    for (int i = 0; i < frame_height; i++) {
      std::memcpy(dst + i * frame_width, y_data + i * y_linesize, frame_width);
    }

    auto *uv_data = sws_output_frame->data[1];
    auto uv_linesize = sws_output_frame->linesize[1];
    for (int i = 0; i < frame_height / 2; i++) {
      std::memcpy(dst + y_size + i * frame_width, uv_data + i * uv_linesize, frame_width);
    }

    return 0;
  }

  void raw_encode_session_t::request_idr_frame() {
  }

  void raw_encode_session_t::request_normal_frame() {
  }

  void raw_encode_session_t::invalidate_ref_frames(int64_t, int64_t) {
  }

  int encode_raw(int64_t frame_nr, raw_encode_session_t &session,
                 safe::mail_raw_t::queue_t<packet_t> &packets,
                 void *channel_data,
                 std::optional<std::chrono::steady_clock::time_point> frame_timestamp) {
    auto *header = reinterpret_cast<raw_frame_header_t *>(session.nv12_data.data());
    header->magic[0] = 'R';
    header->magic[1] = 'A';
    header->magic[2] = 'W';
    header->magic[3] = 'F';
    header->frame_number = static_cast<std::uint32_t>(frame_nr);
    header->width = static_cast<std::uint16_t>(session.frame_width);
    header->height = static_cast<std::uint16_t>(session.frame_height);
    header->y_size = static_cast<std::uint32_t>(session.y_size);
    header->uv_size = static_cast<std::uint32_t>(session.uv_size);

    if (frame_timestamp) {
      auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        frame_timestamp->time_since_epoch());
      header->timestamp_ns = ns.count();
    } else {
      header->timestamp_ns = 0;
    }

    std::vector<std::uint8_t> frame_data(session.nv12_data.size());
    std::memcpy(frame_data.data(), session.nv12_data.data(), session.nv12_data.size());

    auto packet = std::make_unique<packet_raw_generic>(
      std::move(frame_data), frame_nr, true);
    packet->channel_data = channel_data;
    packet->frame_timestamp = frame_timestamp;
    packets->raise(std::move(packet));

    return 0;
  }

  std::unique_ptr<raw_encode_session_t> make_raw_encode_session(const config_t &config, int width, int height) {
    return std::make_unique<raw_encode_session_t>(width, height);
  }

  encoder_t raw {
    "raw"sv,
    std::make_unique<encoder_platform_formats_raw>(),
    {
      {}, {}, {}, {}, {}, {},
      "raw_nv12"s,
    },
    {
      {}, {}, {}, {}, {}, {},
      {},
    },
    {
      {}, {}, {}, {}, {}, {},
      {},
    },
    {
      {}, {}, {}, {}, {}, {},
      "raw_nv12"s,
    },
    PARALLEL_ENCODING
  };
}
