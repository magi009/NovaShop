#include <switch.h>
#include <stdint.h>
#include <string.h>
#include "console_tls.h"

extern const unsigned char novashop_ca_start[];
extern const unsigned char novashop_ca_end[];

static CURLcode import_roots(CURL *curl, void *context, void *userdata)
{
    (void)curl;
    (void)userdata;
    size_t size = (uintptr_t)novashop_ca_end - (uintptr_t)novashop_ca_start;
    Result result = sslContextImportServerPki(context, novashop_ca_start, size,
                                              SslCertificateFormat_Pem, NULL);
    return R_SUCCEEDED(result) ? CURLE_OK : CURLE_SSL_CACERT_BADFILE;
}

CURLcode novashop_curl_trust(CURL *curl)
{
    const curl_version_info_data *info = curl_version_info(CURLVERSION_NOW);
    /* The Switch port passes an SslContext to this callback. */
    if (!info || !info->ssl_version || strcmp(info->ssl_version, "libnx"))
        return CURLE_NOT_BUILT_IN;
    return curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, import_roots);
}
