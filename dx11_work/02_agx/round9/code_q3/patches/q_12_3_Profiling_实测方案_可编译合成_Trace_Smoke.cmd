cl /nologo /std:c++20 /O2 /EHsc /I ps2xRuntime\include ^
     dx11_work\03_impl\smoke\recomp_feedback_profiling.cpp ^
     ps2xRuntime\src\lib\recomp_feedback.cpp ^
     ps2xRuntime\src\lib\recomp_feedback_config.cpp ^
     ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp ^
     /Fe:dx11_work\03_impl\smoke\recomp_feedback_profiling.exe