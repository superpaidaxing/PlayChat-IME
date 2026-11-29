#include "config/ime_config.h"
#include "utils/network_proxy.h"
#include <cstdio>

// Only replace configuration IO. Exercise the actual product's network policy
// and actual curl.
NetworkProxyConfig GetConfiguredNetworkProxy() { return {"none", ""}; }
// The test selects "none", so system-proxy discovery/normalization is outside
// this fixture.
std::string NormalizeNetworkProxyServer(const std::string &server) {
  return server;
}

int main() {
  const auto session =
      NetworkProxy::OpenWinHttpSession(L"PlayChat-offline-test");
  if (session) {
    WinHttpCloseHandle(session);
    std::fprintf(stderr, "FAIL: an offline product opened a WinHTTP session\n");
    return 1;
  }
  CURL *curl = curl_easy_init();
  if (!curl)
    return 2;
  curl_easy_setopt(curl, CURLOPT_URL,
                   "http://127.0.0.1:19843/should-never-be-contacted");
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 100);
  NetworkProxy::ApplyToCurl(curl);
  const auto result = curl_easy_perform(curl);
  curl_easy_cleanup(curl);
  if (result != CURLE_UNSUPPORTED_PROTOCOL) {
    std::fprintf(stderr, "FAIL: HTTP was not rejected before connection (%d)\n",
                 int(result));
    return 3;
  }
  std::puts("PASS: product WinHTTP disabled and curl rejects network protocols "
            "before connecting");
  return 0;
}
