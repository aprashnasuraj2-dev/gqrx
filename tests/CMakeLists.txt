find_package(Threads REQUIRED)

add_executable(gqrx_tx_foundation_test tx_foundation_test.cpp)
target_include_directories(gqrx_tx_foundation_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(gqrx_tx_foundation_test PRIVATE Threads::Threads)

if(Qt6_FOUND)
    set_property(TARGET gqrx_tx_foundation_test PROPERTY CXX_STANDARD 17)
else()
    set_property(TARGET gqrx_tx_foundation_test PROPERTY CXX_STANDARD 14)
endif()

add_test(NAME gqrx_tx_foundation_test COMMAND gqrx_tx_foundation_test)

add_executable(gqrx_tx_dsp_reference_test tx_dsp_reference_test.cpp)
target_include_directories(gqrx_tx_dsp_reference_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

if(Qt6_FOUND)
    set_property(TARGET gqrx_tx_dsp_reference_test PROPERTY CXX_STANDARD 17)
else()
    set_property(TARGET gqrx_tx_dsp_reference_test PROPERTY CXX_STANDARD 14)
endif()

add_test(NAME gqrx_tx_dsp_reference_test COMMAND gqrx_tx_dsp_reference_test)

add_executable(gqrx_tx_settings_test tx_settings_test.cpp)
target_include_directories(gqrx_tx_settings_test PRIVATE ${CMAKE_SOURCE_DIR}/src/applications/gqrx)

if(Qt6_FOUND)
    set_property(TARGET gqrx_tx_settings_test PROPERTY CXX_STANDARD 17)
else()
    set_property(TARGET gqrx_tx_settings_test PROPERTY CXX_STANDARD 14)
endif()

add_test(NAME gqrx_tx_settings_test COMMAND gqrx_tx_settings_test)
