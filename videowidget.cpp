#include "videowidget.h"
#include <QDebug>

// ─────────────────────────────────────────────────────────────────────────────
// GLSL 顶点着色器（Vertex Shader）
//
// 作用：把 CPU 传来的顶点位置/纹理坐标原样传递给片元着色器。
//
// attribute aPos      : 顶点的 NDC 坐标（-1~1），4 个顶点组成全屏四边形
// attribute aTexCoord : 对应的纹理坐标（0~1）
// varying   vTexCoord : 传给片元着色器，GPU 自动插值
// ─────────────────────────────────────────────────────────────────────────────
static const char *kVertSrc = R"glsl(
#version 120
attribute vec2 aPos;
attribute vec2 aTexCoord;
varying   vec2 vTexCoord;
void main() {
    gl_Position = vec4(aPos, 0.0, 1.0);
    vTexCoord   = aTexCoord;
}
)glsl";

// ─────────────────────────────────────────────────────────────────────────────
// GLSL 片元着色器（Fragment Shader）
//
// 作用：对每个像素，从 3 个灰度纹理分别采样 Y/U/V 值，
//       套用 BT.601 标准公式转换为最终 RGB 颜色输出到屏幕。
//
// texY/texU/texV  : 3 个 GL_RED 格式的灰度纹理（每像素 1 字节）
//                   采样返回 vec4，其中 .r 分量就是该平面的值（0.0~1.0）
//
// BT.601 YUV → RGB 公式（studio swing，Y: 16~235，UV: 16~240）：
//   Y'  = Y - 16/255
//   U'  = U - 128/255   （中心化到 -0.5~0.5）
//   V'  = V - 128/255
//   R   = Y' * 1.164 + V' * 1.596
//   G   = Y' * 1.164 - U' * 0.392 - V' * 0.813
//   B   = Y' * 1.164 + U' * 2.017
//
// 这里使用近似简化版（full swing，无 16 的 offset），
// 足够播放器使用，如需严格色彩准确性可换用完整矩阵。
// ─────────────────────────────────────────────────────────────────────────────
static const char *kFragSrc = R"glsl(
#version 120
varying   vec2      vTexCoord;
uniform sampler2D   texY;
uniform sampler2D   texU;
uniform sampler2D   texV;
void main() {
    float y = texture2D(texY, vTexCoord).r;
    float u = texture2D(texU, vTexCoord).r - 0.5;
    float v = texture2D(texV, vTexCoord).r - 0.5;
    // BT.601 YUV → RGB 颜色矩阵
    float r = clamp(y + 1.402  * v,               0.0, 1.0);
    float g = clamp(y - 0.3441 * u - 0.7141 * v,  0.0, 1.0);
    float b = clamp(y + 1.772  * u,               0.0, 1.0);
    gl_FragColor = vec4(r, g, b, 1.0);
}
)glsl";

// ─────────────────────────────────────────────────────────────────────────────
// 全屏四边形顶点数据
// 每个顶点 4 个 GLfloat：(NDC_x, NDC_y, texCoord_s, texCoord_t)
// NDC 坐标范围 -1~1，纹理坐标范围 0~1
// 使用 GL_TRIANGLE_STRIP 画两个三角形拼成矩形：
//   顶点顺序：左上→右上→左下→右下
// ─────────────────────────────────────────────────────────────────────────────
static const GLfloat kQuad[] = {
    -1.0f,  1.0f,   0.0f, 0.0f,   // 左上
     1.0f,  1.0f,   1.0f, 0.0f,   // 右上
    -1.0f, -1.0f,   0.0f, 1.0f,   // 左下
     1.0f, -1.0f,   1.0f, 1.0f,   // 右下
};

// ─────────────────────────────────────────────────────────────────────────────

VideoWidget::VideoWidget(QWidget *parent)
    : QOpenGLWidget(parent)
    , m_vbo(QOpenGLBuffer::VertexBuffer)
{
    setMinimumSize(320, 240);
}

VideoWidget::~VideoWidget()
{
    // 删除 GL 资源前必须先激活对应的 GL 上下文
    makeCurrent();
    if (m_texY) glDeleteTextures(1, &m_texY);
    if (m_texU) glDeleteTextures(1, &m_texU);
    if (m_texV) glDeleteTextures(1, &m_texV);
    m_vbo.destroy();
    doneCurrent();
}

void VideoWidget::initializeGL()
{
    // 初始化当前上下文的 OpenGL 函数指针（glGenTextures 等否则为空指针）
    initializeOpenGLFunctions();
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f); // 背景黑色

    // ── 编译并链接 GLSL shader ────────────────────────────────────────────
    // addShaderFromSourceCode 失败时 log() 中有编译错误信息
    if (!m_program.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertSrc))
        qWarning() << "[VideoWidget] 顶点着色器编译失败:" << m_program.log();
    if (!m_program.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragSrc))
        qWarning() << "[VideoWidget] 片元着色器编译失败:" << m_program.log();
    if (!m_program.link())
        qWarning() << "[VideoWidget] shader 链接失败:" << m_program.log();

    // ── 上传全屏四边形到显存（VBO）────────────────────────────────────────
    m_vbo.create();
    m_vbo.bind();
    m_vbo.allocate(kQuad, sizeof(kQuad));
    m_vbo.release();

    // ── 创建 Y / U / V 三个灰度纹理 ──────────────────────────────────────
    // 每个纹理都是单通道（GL_RED），只存储亮度或色差值
    // GL_LINEAR 过滤：放大缩小时平滑插值，避免像素锯齿
    // GL_CLAMP_TO_EDGE：边缘像素不重复，防止出现黑边缝隙
    auto mkTex = [this](GLuint &t) {
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    mkTex(m_texY);
    mkTex(m_texU);
    mkTex(m_texV);

    qDebug() << "[VideoWidget] 初始化完成 | 渲染器:" << (const char*)glGetString(GL_RENDERER)
             << "| 版本:" << (const char*)glGetString(GL_VERSION);
}

void VideoWidget::resizeGL(int w, int h)
{
    // 让 GL 渲染区域始终与窗口一样大
    glViewport(0, 0, w, h);
}

void VideoWidget::paintGL()
{
    glClear(GL_COLOR_BUFFER_BIT);

    // ── 若有新帧待上传，在 GL 线程中把数据推给 GPU ───────────────────────
    if (m_pendingFrame) {
        // Y 平面：全分辨率，每个像素 1 字节
        uploadTexture(m_texY, m_bufY.data(), m_frameW,   m_frameH,   m_yLS);
        // U/V 平面：YUV420P 中色度平面宽高各缩小一半
        uploadTexture(m_texU, m_bufU.data(), m_frameW/2, m_frameH/2, m_uLS);
        uploadTexture(m_texV, m_bufV.data(), m_frameW/2, m_frameH/2, m_vLS);
        m_hasFrame     = true;
        m_pendingFrame = false;
    }

    if (!m_hasFrame) return; // 还没有任何帧，保持黑屏

    // ── 激活 shader，绑定顶点数据 ─────────────────────────────────────────
    m_program.bind();
    m_vbo.bind();

    // 告诉 GL 如何从 VBO 中读取位置坐标（offset=0，stride=4 floats）
    int posLoc = m_program.attributeLocation("aPos");
    m_program.enableAttributeArray(posLoc);
    m_program.setAttributeBuffer(posLoc, GL_FLOAT, 0, 2, 4 * sizeof(GLfloat));

    // 告诉 GL 如何从 VBO 中读取纹理坐标（offset=2 floats，stride=4 floats）
    int texLoc = m_program.attributeLocation("aTexCoord");
    m_program.enableAttributeArray(texLoc);
    m_program.setAttributeBuffer(texLoc, GL_FLOAT, 2 * sizeof(GLfloat), 2, 4 * sizeof(GLfloat));

    // ── 绑定三个纹理到纹理单元 0/1/2，传入 shader uniform ────────────────
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_texY);
    m_program.setUniformValue("texY", 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, m_texU);
    m_program.setUniformValue("texU", 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, m_texV);
    m_program.setUniformValue("texV", 2);

    // ── 绘制全屏四边形（4 个顶点组成 TRIANGLE_STRIP）────────────────────
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    m_program.disableAttributeArray(posLoc);
    m_program.disableAttributeArray(texLoc);
    m_vbo.release();
    m_program.release();
}

void VideoWidget::uploadTexture(GLuint tex, const uint8_t *data, int w, int h, int linesize)
{
    glBindTexture(GL_TEXTURE_2D, tex);

    // GL_UNPACK_ROW_LENGTH：告知 OpenGL 每行实际有 linesize 个字节（含对齐填充）
    // 若不设置，OpenGL 默认按 w 个字节读每行，会导致画面斜切/错位
    glPixelStorei(GL_UNPACK_ROW_LENGTH, linesize);

    // GL_RED: 单通道纹理（OpenGL 核心模式下替代已废弃的 GL_LUMINANCE）
    // shader 中用 texture2D(...).r 采样得到 0.0~1.0 的浮点值
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RED,
                 w, h, 0, GL_RED, GL_UNSIGNED_BYTE, data);

    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0); // 恢复默认值
}

void VideoWidget::setFrame(const uint8_t *y, const uint8_t *u, const uint8_t *v,
                            int width, int height,
                            int yLineSize, int uLineSize, int vLineSize)
{
    // 保存帧尺寸和 linesize（linesize 可能因内存对齐 > width，必须保存）
    m_frameW = width;
    m_frameH = height;
    m_yLS    = yLineSize;
    m_uLS    = uLineSize;
    m_vLS    = vLineSize;

    // 深拷贝三个平面到 CPU 缓冲区，行数 × linesize（含对齐填充字节一起拷贝）
    // Y 平面：height 行，每行 yLineSize 字节
    m_bufY.assign(y, y + height   * yLineSize);
    // U/V 平面：YUV420P 色度高度 = height/2
    m_bufU.assign(u, u + height/2 * uLineSize);
    m_bufV.assign(v, v + height/2 * vLineSize);

    m_pendingFrame = true;
    update(); // 触发 Qt 在下一个 vsync 前调用 paintGL
}

void VideoWidget::setTestPattern()
{
    // 生成 320×240 YUV420P 彩色渐变测试图，用于验证渲染链路
    const int W = 320, H = 240;
    std::vector<uint8_t> Y(W * H), U((W/2) * (H/2)), V((W/2) * (H/2));

    // Y 亮度平面：从左到右由暗变亮（16=TV最暗 → 235=TV最亮）
    for (int r = 0; r < H; ++r)
        for (int c = 0; c < W; ++c)
            Y[r * W + c] = static_cast<uint8_t>(16 + c * 219 / (W - 1));

    // U(Cb) 色差平面：从上到下变化（影响蓝绿色调）
    for (int r = 0; r < H/2; ++r)
        for (int c = 0; c < W/2; ++c)
            U[r * (W/2) + c] = static_cast<uint8_t>(16 + r * 224 / (H/2 - 1));

    // V(Cr) 色差平面：从左到右变化（影响红色调）
    for (int r = 0; r < H/2; ++r)
        for (int c = 0; c < W/2; ++c)
            V[r * (W/2) + c] = static_cast<uint8_t>(16 + c * 224 / (W/2 - 1));

    // linesize = width（无对齐填充，测试数据是紧密排列的）
    setFrame(Y.data(), U.data(), V.data(), W, H, W, W/2, W/2);
}
