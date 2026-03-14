#ifndef VIDEOWIDGET_H
#define VIDEOWIDGET_H

/*
 * VideoWidget.h
 * ──────────────────────────────────────────────────────────────────────────
 * 功能：使用 OpenGL 在 GPU 上渲染 YUV420P 视频帧。
 *
 * 为什么不用 QPainter / QImage？
 *   - QImage 需要 CPU 将每帧 YUV→RGB 转换，4K/1080p 高帧率会占满一个核心。
 *   - OpenGL GLSL shader 在 GPU 上完成颜色空间转换，CPU 几乎零开销。
 *
 * 渲染流程：
 *   setFrame()
 *     └─ 将 YUV 三平面数据拷贝到 CPU 缓冲区，设 m_pendingFrame = true，
 *        调用 update() 通知 Qt 安排下一次 paintGL
 *   paintGL()
 *     ├─ 若 m_pendingFrame：把 CPU 缓冲区数据上传到 GPU 的 3 个纹理
 *     └─ 绑定纹理 → 运行 GLSL shader（YUV→RGB）→ 渲染全屏四边形
 * ──────────────────────────────────────────────────────────────────────────
 */

#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLBuffer>
#include <vector>
#include <cstdint>

class VideoWidget : public QOpenGLWidget, protected QOpenGLFunctions
{
    Q_OBJECT
public:
    explicit VideoWidget(QWidget *parent = nullptr);
    ~VideoWidget() override;

    /*
     * setFrame() — 提交一帧 YUV420P 数据（可在解码线程调用）
     *
     * y/u/v        : FFmpeg AVFrame->data[0/1/2] 指针
     * width/height : 帧的像素宽高
     * yLineSize    : AVFrame->linesize[0]，Y 平面每行字节数
     *                （FFmpeg 会内存对齐，可能 > width，必须传入！）
     * uLineSize    : AVFrame->linesize[1]，通常 = yLineSize / 2
     * vLineSize    : AVFrame->linesize[2]，通常 = yLineSize / 2
     *
     * 此函数会深拷贝数据到内部缓冲区，调用后 AVFrame 可立即 av_frame_unref。
     */
    void setFrame(const uint8_t *y, const uint8_t *u, const uint8_t *v,
                  int width, int height,
                  int yLineSize, int uLineSize, int vLineSize);

    /*
     * setTestPattern() — 显示彩色渐变测试图
     * 用于在接入真实流之前验证 OpenGL 渲染链路是否正常。
     * 预期效果：彩虹色渐变画面（X 方向亮度变化，Y 方向色调变化）。
     */
    void setTestPattern();

protected:
    void initializeGL() override;  // 编译 GLSL shader、创建纹理、上传顶点 VBO
    void resizeGL(int w, int h) override;  // 调整 GL Viewport 与窗口同步
    void paintGL() override;       // 每帧渲染：上传纹理 + 绘制全屏四边形

private:
    /*
     * uploadTexture() — 将单平面灰度像素上传到指定 GL 纹理
     * tex      : 目标纹理 ID
     * data     : 数据起始地址
     * w / h    : 该平面宽高（U/V 平面 = 视频宽高 / 2）
     * linesize : 每行实际字节数（通过 GL_UNPACK_ROW_LENGTH 跳过对齐填充）
     */
    void uploadTexture(GLuint tex, const uint8_t *data, int w, int h, int linesize);

    // ── OpenGL 资源 ────────────────────────────────────────────────────────
    QOpenGLShaderProgram m_program; // 编译好的顶点+片元 shader 程序
    QOpenGLBuffer        m_vbo;     // 全屏四边形 VBO（位置坐标 + 纹理坐标）

    GLuint m_texY = 0; // Y 亮度纹理，尺寸 = frameW × frameH
    GLuint m_texU = 0; // U(Cb) 蓝色差纹理，尺寸 = frameW/2 × frameH/2
    GLuint m_texV = 0; // V(Cr) 红色差纹理，尺寸 = frameW/2 × frameH/2

    // ── CPU 侧帧缓冲（setFrame 写、paintGL 读后上传 GPU）─────────────────
    std::vector<uint8_t> m_bufY, m_bufU, m_bufV;
    int  m_frameW = 0; // 当前帧宽（像素）
    int  m_frameH = 0; // 当前帧高（像素）
    int  m_yLS    = 0; // Y 平面 linesize（每行字节）
    int  m_uLS    = 0; // U 平面 linesize
    int  m_vLS    = 0; // V 平面 linesize

    bool m_pendingFrame = false; // true = setFrame 已写入新数据，等待 paintGL 上传
    bool m_hasFrame     = false; // true = GPU 纹理中已有有效画面
};

#endif // VIDEOWIDGET_H
