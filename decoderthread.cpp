#include "decoderthread.h"
#include <QDateTime>
#include <QDebug>


extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libswscale/swscale.h>
}

// FFmpeg 错误码转可读字符串
static QString avErr(int errnum) {
  char buf[256];
  av_strerror(errnum, buf, sizeof(buf));
  return QString::fromUtf8(buf);
}

DecoderThread::DecoderThread(QObject *parent) : QThread(parent) {}

DecoderThread::~DecoderThread() {
  stop();
  wait();
}

void DecoderThread::setUrl(const QString &url) { m_url = url; }

void DecoderThread::stop() { m_stop = true; }

void DecoderThread::run() {
  m_stop = false;
  qDebug() << "[Decoder] 开始解码:" << m_url;

  // ── 1. 打开输入流 ────────────────────────────────────────────────────
  // 网络流需要先调用 avformat_network_init()（在 main.cpp 或这里均可）
  AVFormatContext *fmtCtx = nullptr;

  // 超时/重试选项 + HTTP 请求头（B站 CDN 会检查 User-Agent 和 Referer）
  AVDictionary *opts = nullptr;
  av_dict_set(&opts, "rtsp_transport", "tcp", 0);   // RTSP 用 TCP
  av_dict_set(&opts, "stimeout",       "5000000", 0); // 连接超时 5s
  // 模拟浏览器请求头，防止 B站 CDN 返回 403 Forbidden
  av_dict_set(&opts, "user_agent",
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36", 0);
  av_dict_set(&opts, "referer",
      "https://live.bilibili.com/", 0);

  int ret =
      avformat_open_input(&fmtCtx, m_url.toUtf8().constData(), nullptr, &opts);
  av_dict_free(&opts);

  if (ret < 0) {
    emit errorOccurred(QString("[Decoder] 打开输入失败: %1").arg(avErr(ret)));
    return;
  }

  // ── 2. 获取流信息 ─────────────────────────────────────────────────────
  ret = avformat_find_stream_info(fmtCtx, nullptr);
  if (ret < 0) {
    emit errorOccurred(QString("[Decoder] 获取流信息失败: %1").arg(avErr(ret)));
    avformat_close_input(&fmtCtx);
    return;
  }
  qDebug() << "[Decoder] 流信息获取成功, 时长(s):"
           << (fmtCtx->duration > 0 ? fmtCtx->duration / AV_TIME_BASE : -1);

  // ── 3. 找到视频流 index ───────────────────────────────────────────────
  int videoIdx = -1;
  for (unsigned i = 0; i < fmtCtx->nb_streams; ++i) {
    if (fmtCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
      videoIdx = static_cast<int>(i);
      break;
    }
  }
  if (videoIdx < 0) {
    emit errorOccurred("[Decoder] 未找到视频流");
    avformat_close_input(&fmtCtx);
    return;
  }

  AVCodecParameters *par = fmtCtx->streams[videoIdx]->codecpar;
  qDebug() << "[Decoder] 视频流 index:" << videoIdx << "| 分辨率:" << par->width
           << "x" << par->height
           << "| 编码:" << avcodec_get_name(par->codec_id);

  // ── 4. 打开解码器 ─────────────────────────────────────────────────────
  const AVCodec *codec = avcodec_find_decoder(par->codec_id);
  if (!codec) {
    emit errorOccurred(QString("[Decoder] 找不到解码器: %1")
                           .arg(avcodec_get_name(par->codec_id)));
    avformat_close_input(&fmtCtx);
    return;
  }

  AVCodecContext *codecCtx = avcodec_alloc_context3(codec);
  avcodec_parameters_to_context(codecCtx, par);
  codecCtx->thread_count = 0; // 自动选线程数

  ret = avcodec_open2(codecCtx, codec, nullptr);
  if (ret < 0) {
    emit errorOccurred(QString("[Decoder] 打开解码器失败: %1").arg(avErr(ret)));
    avcodec_free_context(&codecCtx);
    avformat_close_input(&fmtCtx);
    return;
  }
  qDebug() << "[Decoder] 解码器已打开:" << codec->name;

  // ── 5. 分配帧内存（frameYUV 整个解码过程复用，不在循环内 unref）───────
  AVFrame *frame = av_frame_alloc();    // 解码输出帧（原始格式）
  AVFrame *frameYUV = av_frame_alloc(); // 转换目标帧（YUV420P）
  // frameYUV 的缓冲区在第一帧拿到真实分辨率后才分配（见循环内）

  AVPacket *pkt = av_packet_alloc();
  SwsContext *swsCtx = nullptr; // 延迟到第一帧创建，用实际 pix_fmt

  // ── 7. 解码主循环 ─────────────────────────────────────────────────────
  // ── 7. 解码主循环 ──────────────────────────────────────────────────
  // 基于 PTS 的帧率控制：
  //   记录播放开始的系统时刻，每帧用 PTS 计算该帧应在什么时刻显示，
  //   再减去已经过去的时间，得到真正需要 sleep 的时岐。
  //   这样无论视频是 25/30/60fps 都能正确播放。
  qint64 startMs = QDateTime::currentMSecsSinceEpoch(); // 开始播放的系统时刻
  double firstPts = -1.0;                               // 第一帧 PTS（秒）
  AVRational timeBase = fmtCtx->streams[videoIdx]->time_base; // 视频流时间基准

  qDebug() << "[Decoder] 进入解码主循环…";
  while (!m_stop) {
    // 7.1 读取一个压缩包
    ret = av_read_frame(fmtCtx, pkt);
    if (ret == AVERROR_EOF) {
      qDebug() << "[Decoder] 文件读取完毕 (EOF)";
      break;
    }
    if (ret < 0) {
      qDebug() << "[Decoder] av_read_frame 错误:" << avErr(ret);
      break;
    }

    // 7.2 只处理视频流的包，其他流（音频等）跳过
    if (pkt->stream_index != videoIdx) {
      av_packet_unref(pkt);
      continue;
    }

    // 7.3 送入解码器
    ret = avcodec_send_packet(codecCtx, pkt);
    av_packet_unref(pkt);
    if (ret < 0) {
      qDebug() << "[Decoder] send_packet 错误:" << avErr(ret);
      continue;
    }

    // 7.4 取出解码帧（一个 packet 可能产生多帧）
    while (!m_stop) {
      ret = avcodec_receive_frame(codecCtx, frame);
      if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
        break;
      if (ret < 0) {
        qDebug() << "[Decoder] receive_frame 错误:" << avErr(ret);
        break;
      }

      // 7.5 用 sws_scale 统一转换为 YUV420P
      // 注意：延迟创建 swsCtx，用 frame->format 而非 codecCtx->pix_fmt，
      //       因为 HEVC 等编码器 codecCtx->pix_fmt 可能与实际帧格式不一致
      if (!swsCtx) {
        swsCtx = sws_getContext(
            frame->width, frame->height,
            static_cast<AVPixelFormat>(frame->format), // 实际帧格式
            frame->width, frame->height, AV_PIX_FMT_YUV420P, SWS_BILINEAR,
            nullptr, nullptr, nullptr);

        // 为 frameYUV 分配缓冲区（只做一次）
        av_frame_unref(frameYUV);
        frameYUV->format = AV_PIX_FMT_YUV420P;
        frameYUV->width = frame->width;
        frameYUV->height = frame->height;
        av_frame_get_buffer(frameYUV, 32); // 32字节对齐
      }

      sws_scale(swsCtx, (const uint8_t *const *)frame->data, frame->linesize, 0,
                frame->height, frameYUV->data, frameYUV->linesize);

      int W = frameYUV->width;
      int H = frameYUV->height;
      int yls = frameYUV->linesize[0];
      int uls = frameYUV->linesize[1];
      int vls = frameYUV->linesize[2];

      // 7.6 深拷贝 YUV 数据到 QByteArray（跨线程信号安全）
      QByteArray yData(reinterpret_cast<char *>(frameYUV->data[0]), H * yls);
      QByteArray uData(reinterpret_cast<char *>(frameYUV->data[1]),
                       H / 2 * uls);
      QByteArray vData(reinterpret_cast<char *>(frameYUV->data[2]),
                       H / 2 * vls);

      // 7.7 通过信号发送给主线程（Qt::QueuedConnection）
      emit frameReady(yData, uData, vData, W, H, yls, uls, vls);

      // 第一帧记录 PTS 作为基准点
      double pts = (frame->pts != AV_NOPTS_VALUE)
                       ? frame->pts * av_q2d(timeBase) // 单位：秒
                       : 0.0;
      if (firstPts < 0)
        firstPts = pts;

      // 计算该帧应在开始后应显示的相对时刻（ms）
      double targetMs = (pts - firstPts) * 1000.0;
      double elapsedMs =
          static_cast<double>(QDateTime::currentMSecsSinceEpoch() - startMs);

      // 若尚未到该帧的显示时刻，sleep 剩余时间
      int sleepMs = static_cast<int>(targetMs - elapsedMs);
      if (sleepMs > 2)
        QThread::msleep(static_cast<unsigned long>(sleepMs));

      // 只释放解码帧，frameYUV 缓冲区保留给下一帧复用
      av_frame_unref(frame);
    }
  }

  // ── 8. 清理资源 ──────────────────────────────────────────────────────
  qDebug() << "[Decoder] 解码结束，清理资源";
  av_packet_free(&pkt);
  av_frame_free(&frame);
  av_frame_free(&frameYUV);
  sws_freeContext(swsCtx);
  avcodec_free_context(&codecCtx);
  avformat_close_input(&fmtCtx);
}
