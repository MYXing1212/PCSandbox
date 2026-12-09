#pragma once

/**
 * BackendStatusSource.h — UI 后端就绪灯的唯一数据来源适配层。
 *
 * 严格遵循 docs/api/BACKEND_STATUS.md：只消费 InferenceManager::backend_status()，
 * UI 不探测 CUDA、不查文件。后端实现尚未提供该方法时返回"接口未接入"的
 * 四个灰化条目（编译期探测，不会误判为就绪），绝不静默当作 ready。
 */

#include <QString>
#include <QVector>

namespace pcdv::app {

struct BackendView {
    QString id;          // ort | torch | trt | open3d
    bool ready = false;
    QString reason;
    QString device;      // GPU | CPU
    bool cudaAvailable = false;
    bool modelFilePresent = false;
    bool engineFilePresent = false;
};

using BackendViewList = QVector<BackendView>;

class BackendStatusSource {
public:
    static BackendViewList refresh();
    static QString displayName(const QString& id);
    static QString iconName(const QString& id);
    /** 当前选择的后端显示名（状态栏文案）。 */
    static QString statusText(const QString& id, const BackendView& view);
};

}  // namespace pcdv::app
