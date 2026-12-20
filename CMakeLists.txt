AC_ADD_SCRIPT("${CMAKE_CURRENT_LIST_DIR}/src")
AC_ADD_CONFIG_FILE("${CMAKE_CURRENT_LIST_DIR}/conf/instance-tools.conf.dist")

set_property(GLOBAL APPEND PROPERTY ACORE_MODULE_TEST_SOURCES
  "${CMAKE_CURRENT_LIST_DIR}/tests/InstanceToolsDatabaseTest.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/tests/ResetPolicyTest.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/tests/ResetPurchaseDatabaseTest.cpp")
set_property(GLOBAL APPEND PROPERTY ACORE_MODULE_TEST_INCLUDES
  "${CMAKE_CURRENT_LIST_DIR}/src")
