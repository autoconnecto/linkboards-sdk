#pragma once
#include "core/Esp32Only.h"

#if defined(AUTOCONNECTO_ESP32_CLIENT) && !defined(LINKBOARDS_USE_CUSTOM_CLIENT)
#include "AutoconnectoSDK.h"
using LinkBoardsSDK = AutoconnectoSDK;
#else
#include "portable/LinkBoardsPortableSDK.h"
using LinkBoardsSDK = LinkBoardsPortableSDK;
#endif
