# algo_sdk/ — 算法 DLL 接口契约（§4）
#
# 两个目标：
#   pcdv_algo_sdk   INTERFACE：纯 C 契约头（主程序 + 三个 DLL 共用，零依赖）
#   pcdv_algo_loader STATIC  ：主程序侧 QLibrary 加载器（Qt6::Core）

add_library(pcdv_algo_sdk INTERFACE)
target_include_directories(pcdv_algo_sdk INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(pcdv_algo_sdk INTERFACE pcdv_common)

if(PCDV_HAVE_QT)
    add_library(pcdv_algo_loader STATIC
        AlgoProvider.cpp
        ProviderRegistry.cpp
    )
    target_include_directories(pcdv_algo_loader PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(pcdv_algo_loader PUBLIC
        Qt6::Core
        pcdv_common
        pcdv_algo_sdk)
endif()

install(FILES PcdvAlgoTypes.h PcdvAlgoApi.h DESTINATION include/pcdv/algo_sdk)
