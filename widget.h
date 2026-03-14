#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>

QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

class VideoWidget;
class DecoderThread;

class Widget : public QWidget {
  Q_OBJECT

public:
  Widget(QWidget *parent = nullptr);
  ~Widget();

private slots:
  void onStartClicked();                    // "连接"按钮
  void onStopClicked();                     // "停止"按钮
  void startPlay(const QString &streamUrl); // 拿到流地址后启动解码

private:
  Ui::Widget *ui;
  VideoWidget *m_video = nullptr;
  DecoderThread *m_decoder = nullptr;
};

#endif // WIDGET_H
