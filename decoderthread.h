#ifndef DECODERTHREAD_H
#define DECODERTHREAD_H

/*
 * DecoderThread.h
 * ──────────────────────────────────────────────────────────────────────────
 * 功能：在独立线程中用 FFmpeg 解码视频（本地文件 或 网络流皆可），
 *       每解码一帧就通过信号 frameReady() 把 YUV 数据发给主线程的
 *       VideoWidget::setFrame()，VideoWidget 会深拷贝并渲染。
 *
 * 使用方式：
 *   DecoderThread *th = new DecoderThread(this);
 *   th->setUrl("E:/ffmpeg/test/demo.mp4");
 *   connect(th, &DecoderThread::frameReady, videoWidget,
 *           [videoWidget](const QByteArray &y, const QByteArray &u,
 *                         const QByteArray &v,
 *                         int w, int h, int yls, int uls, int vls){
 *               videoWidget->setFrame(
 *                   (uint8_t*)y.constData(), (uint8_t*)u.constData(),
 *                   (uint8_t*)v.constData(), w, h, yls, uls, vls);
 *           }, Qt::QueuedConnection);
 *   th->start();
 *
 * 停止方法：
 *   th->stop();   // 设置退出标志，线程会在下次循环时安全退出
 *   th->wait();   // 等待线程结束
 * ──────────────────────────────────────────────────────────────────────────
 */

#include <QByteArray>
#include <QString>
#include <QThread>


class DecoderThread : public QThread {
  Q_OBJECT
public:
  explicit DecoderThread(QObject *parent = nullptr);
  ~DecoderThread() override;

  // 设置要打开的 URL（本地路径 或 rtmp:// / http://xxx.m3u8 均可）
  void setUrl(const QString &url);

  // 请求线程退出（线程会在当前帧处理完后安全停止）
  void stop();

signals:
  /*
   * frameReady — 每解码出一帧触发
   *
   * y / u / v   : YUV 三平面数据（深拷贝，跨线程安全）
   * w / h       : 帧宽/高（像素）
   * yLineSize   : Y 平面每行字节数（含内存对齐填充）
   * uLineSize   : U 平面每行字节数
   * vLineSize   : V 平面每行字节数
   */
  void frameReady(QByteArray y, QByteArray u, QByteArray v, int w, int h,
                  int yLineSize, int uLineSize, int vLineSize);

  // 发生错误时触发（msg 为可读错误描述）
  void errorOccurred(const QString &msg);

protected:
  void run() override;

private:
  QString m_url;
  volatile bool m_stop = false; // 退出标志，stop() 置为 true
};

#endif // DECODERTHREAD_H
