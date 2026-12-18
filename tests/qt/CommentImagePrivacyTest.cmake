# Opt-in offline regression: configure with
# -DCMAKE_PROJECT_EchoMusicNext_INCLUDE=<absolute path to this file>
# Build echo-comment-image-privacy-test, then run ctest -R '^comment-image-privacy$'.
function(echo_add_comment_image_privacy_test)
    qt_add_executable(
        echo-comment-image-privacy-test "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CommentImagePrivacyTest.cpp"
    )
    set_target_properties(echo-comment-image-privacy-test PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    target_link_libraries(echo-comment-image-privacy-test PRIVATE echo_details Qt6::Test)
    add_test(NAME comment-image-privacy COMMAND echo-comment-image-privacy-test)
    set_tests_properties(comment-image-privacy PROPERTIES TIMEOUT 30)
    echo_copy_rust_runtime(echo-comment-image-privacy-test)
endfunction()

if(TARGET echo_details)
    echo_add_comment_image_privacy_test()
else()
    cmake_language(DEFER CALL echo_add_comment_image_privacy_test)
endif()
