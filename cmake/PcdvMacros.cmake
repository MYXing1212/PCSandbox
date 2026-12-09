# PcdvMacros.cmake — PCDV 共享 CMake 宏

include_guard(GLOBAL)

# pcdv_target_common_deps(<target>)：给目标挂公共头文件依赖（Eigen/rapidjson 公开，spdlog 系统级）
macro(pcdv_target_common_deps tgt)
    target_include_directories(${tgt} PUBLIC
        ${PCDV_EIGEN_INCLUDE}
        ${PCDV_RAPIDJSON_INCLUDE})
    if(PCDV_SPDLOG_INCLUDE)
        target_include_directories(${tgt} SYSTEM PUBLIC ${PCDV_SPDLOG_INCLUDE})
    endif()
endmacro()

# pcdv_deploy_dll(<target> <dll_path>)：构建后把 DLL 拷到目标输出目录（就地运行）
function(pcdv_deploy_dll tgt dll_path)
    if(NOT dll_path STREQUAL "" AND EXISTS "${dll_path}")
        add_custom_command(TARGET ${tgt} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dll_path}" "$<TARGET_FILE_DIR:${tgt}>"
            COMMENT "Deploy ${dll_path}")
    endif()
endfunction()

# pcdv_install_with_runtime(<target>)：exe/DLL 安装到 out/install（主程序根）
function(pcdv_install_with_runtime tgt)
    install(TARGETS ${tgt} RUNTIME DESTINATION . LIBRARY DESTINATION .)
endfunction()
