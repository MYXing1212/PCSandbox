#include "BackendSelector.h"

#include "Icons.h"
#include "ThemeTokens.h"

#include <QFont>
#include <QColor>
#include <QPalette>
#include <QSignalBlocker>

namespace pcdv::app {

BackendSelector::BackendSelector(QWidget* parent) : QComboBox(parent) {
    setObjectName(QStringLiteral("backendSelector"));
    setToolTip(QStringLiteral("推理后端全局生效；就绪状态由后端管理器报告"));
    refresh();
    connect(this, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        updateStatusTip();
        emit backendChanged(currentBackend());
    });
}

void BackendSelector::updateStatusTip() {
    const BackendView v = viewFor(currentBackend());
    if (v.id.isEmpty()) {
        setToolTip(QStringLiteral("推理后端全局生效；就绪状态由后端管理器报告"));
    } else if (v.ready) {
        setToolTip(QStringLiteral("当前后端：%1（就绪 · %2）")
                       .arg(BackendStatusSource::displayName(v.id), v.device));
    } else {
        setToolTip(QStringLiteral("当前后端：%1（未就绪：%2）")
                       .arg(BackendStatusSource::displayName(v.id), v.reason));
    }
}

void BackendSelector::refresh() {
    const QString previous = currentBackend();
    const QSignalBlocker blocker(this);
    clear();
    const int iconSize = Icons::size(QStringLiteral("icon-inline"));
    for (const BackendView& v : BackendStatusSource::refresh()) {
        const QString color = v.ready ? QStringLiteral("success") : QStringLiteral("warn");
        addItem(Icons::get(BackendStatusSource::iconName(v.id), iconSize, color),
                BackendStatusSource::displayName(v.id), v.id);
        const int idx = count() - 1;
        setItemData(idx, v.ready, Qt::UserRole + 1);
        setItemData(idx, v.ready ? QStringLiteral("就绪 · ") + v.device
                                 : v.reason, Qt::ToolTipRole);
        QFont f = font();
        f.setItalic(!v.ready);
        setItemData(idx, f, Qt::FontRole);
        if (!v.ready) {
            // 未就绪项灰化（ForegroundRole），配合斜体与 tooltip 原因，展开下拉即可识别
            setItemData(idx, palette().color(QPalette::Disabled, QPalette::Text),
                        Qt::ForegroundRole);
        }
    }
    if (!previous.isEmpty()) setBackend(previous);
    else setCurrentIndex(0);
    updateStatusTip();
}

QString BackendSelector::currentBackend() const {
    return currentData(Qt::UserRole).toString();
}

void BackendSelector::setBackend(const QString& id) {
    const int idx = findData(id, Qt::UserRole);
    if (idx >= 0) setCurrentIndex(idx);
}

BackendView BackendSelector::viewFor(const QString& id) const {
    for (const BackendView& v : BackendStatusSource::refresh()) {
        if (v.id == id) return v;
    }
    return BackendView{};
}

}  // namespace pcdv::app
