if(WIN32)
    add_executable(gs_dx11_q5_compare_test
        tests/gs_dx11_q5_compare_test.cpp
    )
    target_include_directories(gs_dx11_q5_compare_test PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lib/gs/dx11
    )
    target_link_libraries(gs_dx11_q5_compare_test PRIVATE ps2xRuntime)
    add_test(NAME gs_dx11_q5_compare_test COMMAND gs_dx11_q5_compare_test)
endif()