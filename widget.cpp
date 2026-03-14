#include "widget.h"
#include "biliresolver.h"
#include "decoderthread.h"
#include "ui_widget.h"
#include "videowidget.h"
#include <QDebug>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

Widget::Widget(QWidget *parent) : QWidget(parent), ui(new Ui::Widget) {
  ui->setupUi(this);

  // ── 创建 VideoWidget（OpenGL 渲染器）充满窗口 ──────────────────────
  m_video = new VideoWidget(this);
  // 将 VideoWidget 插入到 UI 布局中（在控件下方）
  ui->verticalLayout->addWidget(m_video);

  // 连接按钮点击事件
  connect(ui->connectBtn, &QPushButton::clicked, this, &Widget::onStartClicked);
  connect(ui->stopBtn,    &QPushButton::clicked, this, &Widget::onStopClicked);

  // 测试按钮：直接播放公开测试流（用于验证网络拉流能力，无需 B站 API）
  connect(ui->testBtn, &QPushButton::clicked, this, [this]() {
    ui->statusLabel->setText("正在连接测试流...");
    // 使用 Apple 的公开 HLS 测试流
    startPlay("http://devimages.apple.com/iphone/samples/bipbop/bipbopall.m3u8");
  });
}

Widget::~Widget() {
  if (m_decoder) {
    m_decoder->stop();
    m_decoder->wait();
  }
  delete ui;
}

void Widget::onStartClicked() {
  QString roomIdStr = ui->roomIdEdit->text().trimmed();
  if (roomIdStr.isEmpty()) {
    QMessageBox::warning(this, "错误", "请输入房间号");
    return;
  }

  bool ok;
  int roomId = roomIdStr.toInt(&ok);
  if (!ok || roomId <= 0) {
    QMessageBox::warning(this, "错误", "房间号格式错误");
    return;
  }

  ui->statusLabel->setText("正在获取直播流地址...");
  ui->connectBtn->setEnabled(false);

  // 创建 BiliResolver 获取流地址
  BiliResolver *resolver = new BiliResolver(this);

  connect(resolver, &BiliResolver::resolved, this, [this](const QString &url) {
    ui->statusLabel->setText("正在连接直播流...");
    startPlay(url);
  });

  connect(resolver, &BiliResolver::failed, this,
          [this](const QString &msg) {
            ui->statusLabel->setText("获取失败: " + msg);
            ui->connectBtn->setEnabled(true);
            QMessageBox::critical(this, "错误", msg);
          });

  resolver->resolve(roomId);
}

void Widget::onStopClicked() {
  if (m_decoder) {
    m_decoder->stop();
    m_decoder->wait();
    delete m_decoder;
    m_decoder = nullptr;
  }
  ui->statusLabel->setText("已停止");
  ui->connectBtn->setEnabled(true);
  ui->testBtn->setEnabled(true);
  ui->stopBtn->setEnabled(false);
}

void Widget::startPlay(const QString &streamUrl) {
  qDebug() << "[Widget] 开始播放流:" << streamUrl;

  // 如果已有解码线程，先停止
  if (m_decoder) {
    m_decoder->stop();
    m_decoder->wait();
    delete m_decoder;
  }

  m_decoder = new DecoderThread(this);
  m_decoder->setUrl(streamUrl);

  // 连接信号：解码线程发出 frameReady → 主线程调用 VideoWidget::setFrame
  connect(
      m_decoder, &DecoderThread::frameReady, this,
      [this](QByteArray y, QByteArray u, QByteArray v, int w, int h, int yls,
             int uls, int vls) {
        m_video->setFrame(reinterpret_cast<const uint8_t *>(y.constData()),
                          reinterpret_cast<const uint8_t *>(u.constData()),
                          reinterpret_cast<const uint8_t *>(v.constData()), w,
                          h, yls, uls, vls);
      },
      Qt::QueuedConnection);

  // 错误信号
  connect(m_decoder, &DecoderThread::errorOccurred, this,
          [this](const QString &msg) {
            qWarning() << msg;
            ui->statusLabel->setText("播放错误: " + msg);
            ui->connectBtn->setEnabled(true);
          });

  m_decoder->start();
  ui->statusLabel->setText("正在播放...");
  ui->stopBtn->setEnabled(true);
  ui->connectBtn->setEnabled(false);
  ui->testBtn->setEnabled(false);
  qDebug() << "[Widget] 解码线程已启动";
}
