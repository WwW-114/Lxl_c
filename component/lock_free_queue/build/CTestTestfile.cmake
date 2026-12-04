# CMake generated Testfile for 
# Source directory: /mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue
# Build directory: /mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/build
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test(test_spinlock "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/build/test_spinlock")
set_tests_properties(test_spinlock PROPERTIES  TIMEOUT "60" _BACKTRACE_TRIPLES "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;45;add_test;/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;0;")
add_test(test_spsc_ring "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/build/test_spsc_ring")
set_tests_properties(test_spsc_ring PROPERTIES  TIMEOUT "60" _BACKTRACE_TRIPLES "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;45;add_test;/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;0;")
add_test(test_mpmc_bounded_ring "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/build/test_mpmc_bounded_ring")
set_tests_properties(test_mpmc_bounded_ring PROPERTIES  TIMEOUT "60" _BACKTRACE_TRIPLES "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;45;add_test;/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;0;")
add_test(test_michael_scott_queue "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/build/test_michael_scott_queue")
set_tests_properties(test_michael_scott_queue PROPERTIES  TIMEOUT "60" _BACKTRACE_TRIPLES "/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;45;add_test;/mnt/hgfs/daimacheshi/cpp_internet_study/component/lock_free_queue/CMakeLists.txt;0;")
