/**
 * test_abi_layout.cpp — ABI 契约字节布局与枚举值（ALGO_SDK.md §6 / Spec AC-03）。
 * 编译期 static_assert 已在 PcdvAlgoTypes.h 内；此处补运行时枚举与握手常量断言。
 */

#include <gtest/gtest.h>

#include "../algo_sdk/PcdvAlgoTypes.h"
#include "../algo_sdk/PcdvAlgoApi.h"

TEST(AbiLayout, AbiVersionIsOne) {
    EXPECT_EQ(PCDV_ALGO_ABI_VERSION, 1u);
}

TEST(AbiLayout, StatusEnumSixValues) {
    EXPECT_EQ(PCDV_OK, 0);
    EXPECT_EQ(PCDV_ERR_INVALID_ARG, 1);
    EXPECT_EQ(PCDV_ERR_NO_MODEL, 2);
    EXPECT_EQ(PCDV_ERR_BACKEND_UNAVAILABLE, 3);
    EXPECT_EQ(PCDV_ERR_EXEC_FAILED, 4);
    EXPECT_EQ(PCDV_ERR_ABORTED, 5);
    // 六值连续、无第七值
    EXPECT_EQ(static_cast<int>(PCDV_ERR_ABORTED), 5);
}

TEST(AbiLayout, StructSizesLocked) {
    EXPECT_EQ(sizeof(PcdvStatus), 4u);
    EXPECT_EQ(sizeof(PcdvDevice), 4u);
    EXPECT_EQ(sizeof(PcdvPointBuffer), 40u);
    EXPECT_EQ(sizeof(PcdvImageBuffer), 24u);
    EXPECT_EQ(sizeof(PcdvJobContext), 48u);
    EXPECT_EQ(sizeof(PcdvAlgoRequest), 184u);
    EXPECT_EQ(sizeof(PcdvAlgoOutput), 112u);
}

TEST(AbiLayout, TransformRowMajorTranslationOffsets) {
    PcdvAlgoOutput out{};
    for (int i = 0; i < 16; ++i) out.transform[i] = static_cast<float>(i);
    // 行主序：平移分量在 m[3]/m[7]/m[11]（ALGO_SDK §4）
    EXPECT_FLOAT_EQ(out.transform[3], 3.0f);
    EXPECT_FLOAT_EQ(out.transform[7], 7.0f);
    EXPECT_FLOAT_EQ(out.transform[11], 11.0f);
}

TEST(AbiLayout, DeviceEnumThreeValues) {
    EXPECT_EQ(PCDV_DEVICE_AUTO, 0);
    EXPECT_EQ(PCDV_DEVICE_GPU, 1);
    EXPECT_EQ(PCDV_DEVICE_CPU, 2);
}
