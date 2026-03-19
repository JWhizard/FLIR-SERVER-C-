#include "camera_driver.h"
#include <iostream>

namespace flir {

RTSPStream::RTSPStream(const std::string& rtsp_url, const std::string& camera_type)
    : rtsp_url_(rtsp_url),
      camera_type_(camera_type),
      connected_(false),
      frame_counter_(0),
      format_ctx_(nullptr),
      codec_ctx_(nullptr),
      av_frame_(nullptr),
      av_packet_(nullptr),
      sws_ctx_(nullptr),
      video_stream_index_(-1),
      current_timestamp_ns_(0) {
  // Initialize FFmpeg
  // av_register_all(); // Not needed in newer FFmpeg
  // avformat_network_init(); // Not needed in newer FFmpeg
}

RTSPStream::~RTSPStream() {
  disconnect();
}

bool RTSPStream::connect() {
  AVDictionary* options = nullptr;
  av_dict_set(&options, "rtsp_transport", "tcp", 0);
  av_dict_set(&options, "stimeout", "5000000", 0); // 5 seconds timeout

  if (avformat_open_input(&format_ctx_, rtsp_url_.c_str(), nullptr, &options) < 0) {
    return false;
  }

  if (avformat_find_stream_info(format_ctx_, nullptr) < 0) {
    disconnect();
    return false;
  }

  video_stream_index_ = -1;
  for (unsigned int i = 0; i < format_ctx_->nb_streams; i++) {
    if (format_ctx_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      video_stream_index_ = i;
      break;
    }
  }

  if (video_stream_index_ == -1) {
    disconnect();
    return false;
  }

  AVCodecParameters* codecpar = format_ctx_->streams[video_stream_index_]->codecpar;
  const AVCodec* codec = avcodec_find_decoder(codecpar->codec_id);
  if (!codec) {
    disconnect();
    return false;
  }

  codec_ctx_ = avcodec_alloc_context3(codec);
  if (!codec_ctx_) {
    disconnect();
    return false;
  }

  if (avcodec_parameters_to_context(codec_ctx_, codecpar) < 0) {
    disconnect();
    return false;
  }

  if (avcodec_open2(codec_ctx_, codec, nullptr) < 0) {
    disconnect();
    return false;
  }

  av_frame_ = av_frame_alloc();
  av_packet_ = av_packet_alloc();

  connected_ = true;
  return true;
}

bool RTSPStream::disconnect() {
  if (sws_ctx_) {
    sws_freeContext(sws_ctx_);
    sws_ctx_ = nullptr;
  }
  if (av_packet_) {
    av_packet_free(&av_packet_);
    av_packet_ = nullptr;
  }
  if (av_frame_) {
    av_frame_free(&av_frame_);
    av_frame_ = nullptr;
  }
  if (codec_ctx_) {
    avcodec_free_context(&codec_ctx_);
    codec_ctx_ = nullptr;
  }
  if (format_ctx_) {
    avformat_close_input(&format_ctx_);
    format_ctx_ = nullptr;
  }
  connected_ = false;
  return true;
}

bool RTSPStream::get_frame(CameraFrame& frame) {
  if (!connected_ || !format_ctx_) {
    return false;
  }

  while (av_read_frame(format_ctx_, av_packet_) >= 0) {
    if (av_packet_->stream_index == video_stream_index_) {
      // Extract timestamp from raw packet data (SEI NALs)
      uint64_t found_ts = TimestampExtractor::extract_timestamp_from_h264_buffer(
          av_packet_->data, av_packet_->size);
      
      if (found_ts > 0) {
        current_timestamp_ns_ = found_ts;
      }

      if (avcodec_send_packet(codec_ctx_, av_packet_) == 0) {
        while (avcodec_receive_frame(codec_ctx_, av_frame_) == 0) {
          // Convert frame to OpenCV format (BGR)
          if (!sws_ctx_) {
            sws_ctx_ = sws_getContext(
                codec_ctx_->width, codec_ctx_->height, codec_ctx_->pix_fmt,
                codec_ctx_->width, codec_ctx_->height, AV_PIX_FMT_BGR24,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
          }

          cv::Mat img(codec_ctx_->height, codec_ctx_->width, CV_8UC3);
          uint8_t* dest[4] = {img.data, nullptr, nullptr, nullptr};
          int dest_linesize[4] = {static_cast<int>(img.step[0]), 0, 0, 0};

          sws_scale(sws_ctx_, av_frame_->data, av_frame_->linesize, 0,
                    codec_ctx_->height, dest, dest_linesize);

          frame.data = img.clone();
          frame.frame_id = frame_counter_++;
          frame.camera_type = camera_type_;
          frame.capture_time_ms = TimestampExtractor::get_system_time_us() / 1000;
          frame.hardware_timestamp_ns = current_timestamp_ns_;
          frame.hardware_timestamp_ms = current_timestamp_ns_ / 1000000;

          // Set default values for metadata
          frame.exposure_us = 0.0f;
          frame.zoom_magnification = 1.0f;
          frame.pan_degrees = 0.0f;
          frame.tilt_degrees = 0.0f;
          frame.ptz_source = PTZSource::ESTIMATED;
          frame.latency_ms = 0.0;

          av_packet_unref(av_packet_);
          return true;
        }
      }
    }
    av_packet_unref(av_packet_);
  }

  return false;
}

double RTSPStream::get_fps() const {
  if (!format_ctx_ || video_stream_index_ == -1) {
    return 0.0;
  }
  AVStream* st = format_ctx_->streams[video_stream_index_];
  return av_q2d(st->r_frame_rate);
}

cv::Size RTSPStream::get_resolution() const {
  if (!codec_ctx_) {
    return cv::Size(0, 0);
  }
  return cv::Size(codec_ctx_->width, codec_ctx_->height);
}

uint64_t RTSPStream::extract_hardware_timestamp(const cv::Mat& frame_data) {
  // Not used in FFmpeg implementation
  return 0;
}

}  // namespace flir
