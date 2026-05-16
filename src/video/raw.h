#pragma once

#include "src/video.h"

namespace video {
  #pragma pack(push, 1)
  struct raw_frame_header_t {
    char magic[4] = {'R', 'A', 'W', 'F'};
    std::uint32_t frame_number = 0;
    std::uint16_t width = 0;
    std::uint16_t height = 0;
    std::int64_t timestamp_ns = 0;
    std::uint32_t y_size = 0;
    std::uint32_t uv_size = 0;
  };
  #pragma pack(pop)

  static_assert(sizeof(raw_frame_header_t) == 28, "Raw frame header must be 28 bytes");

  constexpr std::uint32_t VIDEO_FORMAT_RAW_NV12 = 0x10000;
  constexpr std::uint32_t SCM_RAW_NV12 = 0x01000000;
  constexpr int VIDEO_FORMAT_INDEX_RAW = 3;

  struct encoder_platform_formats_raw : encoder_platform_formats_t {
    encoder_platform_formats_raw() {
      dev_type = platf::mem_type_e::system;
      pix_fmt_8bit = platf::pix_fmt_e::nv12;
      pix_fmt_10bit = platf::pix_fmt_e::p010;
      pix_fmt_yuv444_8bit = platf::pix_fmt_e::unknown;
      pix_fmt_yuv444_10bit = platf::pix_fmt_e::unknown;
    }
  };

  struct raw_encode_device_t : platf::encode_device_t {
    int convert(platf::img_t &img) override {
      current_img = &img;
      return 0;
    }

    platf::img_t *current_img = nullptr;
  };

  class raw_encode_session_t : public encode_session_t {
  public:
    explicit raw_encode_session_t(int width, int height);

    int convert(platf::img_t &img) override;
    void request_idr_frame() override;
    void request_normal_frame() override;
    void invalidate_ref_frames(int64_t first_frame, int64_t last_frame) override;

    int frame_width;
    int frame_height;

    std::vector<std::uint8_t> nv12_data;
    std::size_t y_size = 0;
    std::size_t uv_size = 0;

  private:
    bool sws_initialized = false;
    sws_t sws;
    avcodec_frame_t sws_input_frame;
    avcodec_frame_t sws_output_frame;
  };

  int encode_raw(int64_t frame_nr, raw_encode_session_t &session,
                 safe::mail_raw_t::queue_t<packet_t> &packets,
                 void *channel_data,
                 std::optional<std::chrono::steady_clock::time_point> frame_timestamp);

  std::unique_ptr<raw_encode_session_t> make_raw_encode_session(const config_t &config, int width, int height);

  extern encoder_t raw;
}
