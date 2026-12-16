#pragma once

/**
 * DepthImageView.h — 深度图二维显示控件（P0-F-04）。
 *
 * 灰度 / 伪彩（Viridis）两种显示方式，使用 DepthImage::normalized 的同一份
 * 归一化结果着色；左侧叠加标题、尺寸、位深、原始值域与标定状态，伪彩时右侧
 * 绘制原始数值色标。无 OpenGL 依赖，纯 QPainter 绘制，覆盖在主视口之上。
 */

#include "../common/DepthImage.h"

#include <QImage>
#include <QWidget>
#include <memory>

namespace pcdv::render {

class DepthImageView : public QWidget {
    Q_OBJECT
public:
    explicit DepthImageView(QWidget* parent = nullptr);

    void setImage(std::shared_ptr<pcdv::DepthImage> image, const QString& title = QString());
    void clearImage();
    bool hasImage() const { return m_image != nullptr && !m_pixels.empty(); }

    void setPseudoColor(bool on);
    bool pseudoColor() const { return m_pseudo; }

    void setTitle(const QString& title);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    void rebuildImage();

    std::shared_ptr<pcdv::DepthImage> m_image;
    std::vector<float> m_pixels;   // 归一化 [0,1]
    QImage m_rgb;                  // RGB888 缓存
    QString m_title;
    bool m_pseudo = true;
};

}  // namespace pcdv::render
