#pragma once

/**
 * AlgorithmParamForm.h — pcdv_param_schema() 驱动的上下文参数表单。
 * 字段全部由 DLL schema 生成，不手写死算法参数；类型 double/int/bool/enum/string。
 */

#include <QJsonObject>
#include <QWidget>

class QFormLayout;

namespace pcdv::app {

class AlgorithmParamForm : public QWidget {
    Q_OBJECT
public:
    explicit AlgorithmParamForm(QWidget* parent = nullptr);

    /** 解析 schema JSON 并重建表单；失败时显示 Empty 引导。 */
    bool setSchema(const QString& schemaJson);
    void clear();
    QJsonObject values() const;
    /** 按 key 写回已有字段（AI 工具 ui_set_params / 快照恢复用）；返回实际写入字段数。 */
    int applyValues(const QJsonObject& values);

private:
    struct Field {
        QString key;
        QString type;
        QWidget* widget = nullptr;
    };

    QFormLayout* m_form = nullptr;
    QVector<Field> m_fields;
};

}  // namespace pcdv::app
