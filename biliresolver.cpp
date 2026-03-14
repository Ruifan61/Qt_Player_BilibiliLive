#include "biliresolver.h"
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

BiliResolver::BiliResolver(QObject *parent)
    : QObject(parent), m_nam(nullptr) {}

void BiliResolver::resolve(int roomId) {
    // B站直播流 API（无需登录，quality=4 最高画质）
    QString url = QString("https://api.live.bilibili.com/room/v1/Room/playUrl"
                          "?cid=%1&quality=4&platform=web")
                      .arg(roomId);

    qDebug() << "[BiliResolver] 使用 curl 请求 API:" << url;

    // 用 QProcess 调用系统 curl（Windows 10+ 自带）
    // 这样绕过 Qt 的 TLS 问题，直接用系统的 SSL 库
    QProcess *proc = new QProcess(this);

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, [this, proc](int exitCode, QProcess::ExitStatus) {
        proc->deleteLater();

        if (exitCode != 0) {
            QString errOut = proc->readAllStandardError();
            emit failed(QString("[BiliResolver] curl 执行失败(code=%1): %2")
                        .arg(exitCode).arg(errOut));
            return;
        }

        QByteArray data = proc->readAllStandardOutput();
        qDebug() << "[BiliResolver] 响应长度:" << data.size();

        QJsonParseError err;
        QJsonDocument doc = QJsonDocument::fromJson(data, &err);
        if (err.error != QJsonParseError::NoError) {
            qWarning() << "[BiliResolver] 原始响应:" << data.left(500);
            emit failed(QString("[BiliResolver] JSON 解析失败: %1")
                        .arg(err.errorString()));
            return;
        }

        QJsonObject root = doc.object();
        int code = root["code"].toInt(-1);
        if (code != 0) {
            QString msg = root["message"].toString();
            emit failed(QString("[BiliResolver] API 返回错误 code=%1: %2")
                        .arg(code).arg(msg));
            return;
        }

        // 解析流地址：data.durl[0].url
        QJsonArray durl = root["data"].toObject()["durl"].toArray();
        if (durl.isEmpty()) {
            emit failed("[BiliResolver] 未找到直播流（直播间未开播？）");
            return;
        }

        QString streamUrl = durl[0].toObject()["url"].toString();
        if (streamUrl.isEmpty()) {
            emit failed("[BiliResolver] 流 URL 为空");
            return;
        }

        qDebug() << "[BiliResolver] 获取到流地址:" << streamUrl.left(80) << "...";
        emit resolved(streamUrl);
    });

    // 启动 curl 进程
    // -s 静默模式, -L 跟随重定向, -H 设置请求头
    QStringList args;
    args << "-s" << "-L"
         << "-H" << "User-Agent: Mozilla/5.0 (Windows NT 10.0; Win64; x64)"
         << "-H" << "Referer: https://live.bilibili.com/"
         << url;

    proc->start("curl", args);
}
