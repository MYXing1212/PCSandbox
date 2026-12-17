#pragma once

/**
 * BackendSelector.h — 推理后端 4 选 1 下拉（UIUX §6.6）。
 * 就绪状态完全来自 backend_status()；未就绪项灰化 + tooltip reason，
 * 切换后由调用方即时更新状态栏（150ms 收敛）。
 */

#include "BackendStatusSource.h"

#include <QComboBox>

namespace pcdv::app {

class BackendSelector : public QComboBox {
    Q_OBJECT
public:
    explicit BackendSelector(QWidget* parent = nullptr);

    void refresh();
    QString currentBackend() const;
    void setBackend(const QString& id);
    BackendView viewFor(const QString& id) const;
    /** 把当前后端的就绪状态/未就绪原因同步到下拉框自身 tooltip。 */
    void updateStatusTip();

signals:
    void backendChanged(const QString& id);
};

}  // namespace pcdv::app
