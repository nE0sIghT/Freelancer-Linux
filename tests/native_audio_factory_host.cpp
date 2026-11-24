#include "linux_port/native_audio_factory.h"

// The host owns activation. The unchanged API fixtures do not replace COM,
// providers or CoInitialize with test-local behavior.
#ifdef FL_AUDIO_TEST_NO_ARGS
int fl_audio_contract_main();
#else
int fl_audio_contract_main(int, char**);
#endif
int main(int argc, char** argv)
{
    if (fl_port::init_directsound_factory() < 0) return 2;
#ifdef FL_AUDIO_TEST_NO_ARGS
    const int result = fl_audio_contract_main();
#else
    const int result = fl_audio_contract_main(argc, argv);
#endif
    fl_port::shutdown_directsound_factory();
    return result;
}
