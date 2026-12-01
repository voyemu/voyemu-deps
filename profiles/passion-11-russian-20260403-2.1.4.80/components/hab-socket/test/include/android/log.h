#ifndef VOYEMU_TEST_ANDROID_LOG_H
#define VOYEMU_TEST_ANDROID_LOG_H
/* Host test declaration of the one liblog call of the Android libuhab. */
enum {
    ANDROID_LOG_INFO = 4
};
int __android_log_write(int priority, const char *tag, const char *text);
#endif
