#include "widget.h"

#include <QApplication>
#include <QSurfaceFormat>

extern "C" {
#include <libavformat/avformat.h>
}

int main(int argc, char *argv[]) {
  // FFmpeg 网络协议全局初始化（必须在打开任何网络 URL 前调用）
  avformat_network_init();

  QApplication a(argc, argv);

  // 全局设置 OpenGL 格式：
  // - 版本 2.1 + CompatibilityProfile 确保 GL_LUMINANCE/GL_LUMINANCE8
  //   纹理格式可用（OpenGL 3.0 Core Profile 起该格式被移除）
  // - 必须在第一个 QOpenGLWidget 创建之前调用
  QSurfaceFormat fmt;
  fmt.setVersion(2, 1);
  fmt.setProfile(QSurfaceFormat::CompatibilityProfile);
  QSurfaceFormat::setDefaultFormat(fmt);

  Widget w;
  w.show();
  int ret = a.exec();

  avformat_network_deinit(); // 程序退出时释放网络资源
  return ret;
}
