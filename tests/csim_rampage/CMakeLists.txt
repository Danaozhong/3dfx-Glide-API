glide_add_gtest(csim_rampage_test
    SOURCES rampage_sim_test.cpp
    LIBRARIES csim_rampage
)
target_compile_features(csim_rampage_test PRIVATE cxx_std_17)
