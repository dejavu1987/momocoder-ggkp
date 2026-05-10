#include "CloudSync.h"
#include <WiFiClientSecure.h>

#ifndef DEVICE_TOKEN
#define DEVICE_TOKEN  "YOUR_DEVICE_TOKEN"
#endif

static const char*    HOST = "momoggkp.vercel.app";
static const uint16_t PORT = 443;
static const unsigned long READ_TIMEOUT_MS = 6000;
static const size_t   MAX_RESPONSE_BYTES = 16 * 1024;

// Shared transport for push/restore/list. method = "GET" or "PUT". Body
// is non-empty only on PUT. path is the request path including any
// dynamic segment (e.g. "/api/pages-backup", "/api/pages-backup/list",
// "/api/pages-backup/at/3"). Caller has already associated to Wi-Fi
// (we're running inside the editor server, so STA is up).
static CloudResult doRequest(const char* method, const char* path,
                             const String* body) {
  CloudResult r{false, -1, String()};

  WiFiClientSecure cli;
  cli.setInsecure();
  cli.setTimeout(READ_TIMEOUT_MS / 1000);

  unsigned long t0 = millis();
  if (!cli.connect(HOST, PORT)) {
    Serial.printf("[CLOUD] tls connect failed after %lums\n", millis() - t0);
    r.httpStatus = -1;
    return r;
  }
  Serial.printf("[CLOUD] tls connected in %lums\n", millis() - t0);

  cli.print(method);
  cli.print(" ");
  cli.print(path);
  cli.print(" HTTP/1.1\r\nHost: ");
  cli.print(HOST);
  cli.print("\r\nUser-Agent: GGKP/1\r\nAuthorization: Bearer ");
  cli.print(DEVICE_TOKEN);
  cli.print("\r\nConnection: close\r\n");
  if (body) {
    cli.print("Content-Type: application/json\r\nContent-Length: ");
    cli.print(body->length());
    cli.print("\r\n\r\n");
    cli.print(*body);
  } else {
    cli.print("\r\n");
  }

  unsigned long deadline = millis() + READ_TIMEOUT_MS;
  while (!cli.available() && cli.connected() && millis() < deadline) {
    delay(10);
  }
  if (!cli.available()) {
    Serial.println("[CLOUD] read timeout");
    cli.stop();
    r.httpStatus = -2;
    return r;
  }

  String statusLine = cli.readStringUntil('\n');
  statusLine.trim();
  Serial.printf("[CLOUD] %s -> \"%s\"\n", method, statusLine.c_str());

  int sp = statusLine.indexOf(' ');
  if (sp <= 0) {
    cli.stop();
    r.httpStatus = -3;
    return r;
  }
  r.httpStatus = statusLine.substring(sp + 1, sp + 4).toInt();

  // Skip remaining headers up to the blank line.
  while (cli.connected() || cli.available()) {
    String line = cli.readStringUntil('\n');
    if (line.length() <= 1) break;  // "" or "\r"
  }

  // Drain body.
  while ((cli.available() || cli.connected()) &&
         r.body.length() < MAX_RESPONSE_BYTES) {
    while (cli.available() && r.body.length() < MAX_RESPONSE_BYTES) {
      r.body += (char)cli.read();
    }
    if (!cli.connected()) break;
    if (millis() > deadline) break;
    delay(2);
  }
  cli.stop();

  r.ok = (r.httpStatus >= 200 && r.httpStatus < 300);
  Serial.printf("[CLOUD] body=%u status=%d ok=%d\n",
                (unsigned)r.body.length(), r.httpStatus, r.ok);
  return r;
}

CloudResult cloudPush(const String& pagesJson) {
  Serial.printf("[CLOUD] push %u bytes\n", (unsigned)pagesJson.length());
  return doRequest("PUT", "/api/pages-backup", &pagesJson);
}

CloudResult cloudRestore() {
  Serial.println("[CLOUD] restore (latest)");
  return doRequest("GET", "/api/pages-backup", nullptr);
}

CloudResult cloudListBackups() {
  Serial.println("[CLOUD] list");
  return doRequest("GET", "/api/pages-backup/list", nullptr);
}

CloudResult cloudRestoreAt(int idx) {
  Serial.printf("[CLOUD] restore at idx=%d\n", idx);
  char path[40];
  snprintf(path, sizeof(path), "/api/pages-backup/at/%d", idx);
  return doRequest("GET", path, nullptr);
}
