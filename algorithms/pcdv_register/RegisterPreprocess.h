#pragma once

/**
 * RegisterPreprocess.h — GeoTransformer 尺度归一（Spec §11 / AC-06）。
 * 训练体素 2.5cm 与 models/register/voxel.json 同源；工业件尺度不一致时显式归一并提示用户。
 */

#include "../../algo_sdk/PcdvAlgoApi.h"

namespace pcdv::algo {

struct VoxelConfig {
    double voxelSizeCm = 2.5;   // 训练体素尺度
    bool loaded = false;
};

/** 从 model_dir/register/voxel.json 读取体素配置；不存在返回默认 2.5 并 loaded=false。 */
VoxelConfig loadVoxelConfig(const char* modelDir);

/**
 * 归一尺度到训练体素：估算点平均间距 → 缩放因子，使体素尺寸对齐。
 * 返回缩放因子（写 log 提示用户）；factor=1 表示无需归一。
 */
double normalizeScale(const PcdvPointBuffer& cloud, double voxelSizeCm);

}  // namespace pcdv::algo
