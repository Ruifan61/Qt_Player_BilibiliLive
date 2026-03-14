#ifndef BILIRESOLVER_H
#define BILIRESOLVER_H

/*
 * BiliResolver.h
 * ──────────────────────────────────────────────────────────────────────────
 * 功能：根据 B站直播间房间号，通过 B站公开 API 获取真实直播流 URL。
 *
 * 使用方式：
 *   BiliResolver *r = new BiliResolver(this);
 *   connect(r, &BiliResolver::resolved, this, [](const QString &url) {
 *       // url 是可以直接传给 DecoderThread::setUrl() 的 FLV 直播流地址
 *   });
 *   connect(r, &BiliResolver::failed, this, [](const QString &msg) {
 *       qWarning() << msg;
 *   });
 *   r->resolve(123456); // 传入直播间号（不是 UID）
 *
 * API 说明：
 *   GET https://api.live.bilibili.com/room/v1/Room/playUrl
 *       ?cid=<roomId>&quality=4&platform=web
 *   返回 JSON，data.durl[0].url 即为 FLV 直播流地址。
 *   quality=4 表示最高画质，不需要登录即可访问。
 * ──────────────────────────────────────────────────────────────────────────
 */

#include <QObject>
#include <QString>

class BiliResolver : public QObject
{
    Q_OBJECT
public:
    explicit BiliResolver(QObject *parent = nullptr);

    // 传入直播间号（房间 ID，不是 UID），异步获取流 URL
    void resolve(int roomId);

signals:
    // 成功：url 为可直接播放的 FLV/m3u8 地址
    void resolved(const QString &url);

    // 失败：msg 为错误描述
    void failed(const QString &msg);

private:
    void *m_nam; // 保留兼容（未使用）
};

#endif // BILIRESOLVER_H
