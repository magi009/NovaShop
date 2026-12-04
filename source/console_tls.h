#ifndef NOVASHOP_CONSOLE_TLS_H
#define NOVASHOP_CONSOLE_TLS_H

#include <curl/curl.h>

#ifdef NOVASHOP_CONSOLE
CURLcode novashop_curl_trust(CURL *curl);
#endif

#endif
