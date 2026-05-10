#include "EditorServer.h"
#include "CloudSync.h"
#include "PagesConfig.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiServer.h>
#include <WiFiClient.h>
#include <ArduinoJson.h>
#include <LittleFS.h>

static WiFiServer server(80);
static bool       running = false;

static const size_t MAX_HEADER     = 2048;
static const size_t MAX_BODY       = 8192;
static const unsigned long REQ_TIMEOUT_MS = 5000;

void editorServerStart() {
  if (running) return;
  server.begin();
  running = true;
  Serial.println("[EDITOR-SRV] listening on :80");
}

void editorServerStop() {
  if (!running) return;
  server.stop();
  running = false;
  Serial.println("[EDITOR-SRV] stopped");
}

// Read and parse one HTTP request. Caller is responsible for closing the
// client. Returns true on a complete header read; on PUT the body is
// available in `body` (capped to MAX_BODY).
struct Req {
  String method;
  String path;
  size_t contentLen;
  String body;
};

static bool readRequest(WiFiClient& cli, Req& r) {
  unsigned long deadline = millis() + REQ_TIMEOUT_MS;
  String header;
  while (millis() < deadline) {
    while (cli.available()) {
      int c = cli.read();
      if (c < 0) break;
      header += (char)c;
      if (header.length() >= 4 && header.endsWith("\r\n\r\n")) goto headerDone;
      if (header.length() > MAX_HEADER) return false;
    }
    delay(2);
  }
  return false;
 headerDone:
  int sp1 = header.indexOf(' ');
  int sp2 = header.indexOf(' ', sp1 + 1);
  if (sp1 < 0 || sp2 < 0) return false;
  r.method = header.substring(0, sp1);
  r.path   = header.substring(sp1 + 1, sp2);

  r.contentLen = 0;
  int cl = header.indexOf("Content-Length:");
  if (cl < 0) cl = header.indexOf("content-length:");
  if (cl >= 0) {
    int eol = header.indexOf("\r\n", cl);
    r.contentLen = (size_t)header.substring(cl + 15, eol).toInt();
  }

  if (r.contentLen > 0) {
    if (r.contentLen > MAX_BODY) {
      // Don't read the body. Return true so the caller can send 413
      // based on r.contentLen instead of the generic 400 path.
      return true;
    }
    r.body.reserve(r.contentLen);
    deadline = millis() + REQ_TIMEOUT_MS;
    while (r.body.length() < r.contentLen && millis() < deadline) {
      while (cli.available() && r.body.length() < r.contentLen) {
        int c = cli.read();
        if (c < 0) break;
        r.body += (char)c;
      }
      delay(2);
    }
    if (r.body.length() < r.contentLen) return false;
  }
  return true;
}

static void sendStatus(WiFiClient& cli, int code, const char* phrase,
                       const char* contentType, const String& body) {
  cli.printf("HTTP/1.1 %d %s\r\n", code, phrase);
  cli.printf("Content-Type: %s\r\n", contentType);
  cli.printf("Content-Length: %u\r\n", (unsigned)body.length());
  cli.print("Connection: close\r\n\r\n");
  cli.print(body);
}

static void sendJson(WiFiClient& cli, int code, const char* phrase,
                     const String& body) {
  sendStatus(cli, code, phrase, "application/json", body);
}

static void send404(WiFiClient& cli) {
  sendStatus(cli, 404, "Not Found", "text/plain", String("not found\n"));
}

static void send413(WiFiClient& cli) {
  sendStatus(cli, 413, "Payload Too Large", "application/json",
             String("{\"ok\":false,\"error\":\"body too large\"}"));
}

static void serveRoot(WiFiClient& cli) {
  File f = LittleFS.open("/editor.html", "r");
  if (!f) {
    sendStatus(cli, 500, "Internal Server Error", "text/plain",
               String("/editor.html missing — run 'pio run -t uploadfs'\n"));
    return;
  }
  size_t sz = f.size();
  cli.printf("HTTP/1.1 200 OK\r\n"
             "Content-Type: text/html; charset=utf-8\r\n"
             "Content-Length: %u\r\n"
             "Connection: close\r\n\r\n",
             (unsigned)sz);
  uint8_t buf[512];
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    cli.write(buf, n);
  }
  f.close();
}

static void dispatch(WiFiClient& cli, const Req& r) {
  Serial.printf("[EDITOR-SRV] %s %s len=%u\n",
                r.method.c_str(), r.path.c_str(), (unsigned)r.contentLen);
  if (r.method == "GET" && r.path == "/") {
    serveRoot(cli);
    return;
  }
  if (r.method == "GET" && r.path == "/api/pages") {
    String body;
    pagesConfigSerialize(body);
    sendJson(cli, 200, "OK", body);
    return;
  }
  if (r.method == "GET" && r.path == "/api/symbols") {
    String body;
    pagesConfigSymbolsJson(body);
    sendJson(cli, 200, "OK", body);
    return;
  }
  if (r.method == "PUT" && r.path == "/api/pages") {
    String em, ea;
    bool ok = pagesConfigApply(r.body.c_str(), r.body.length(), em, ea);
    if (ok) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      doc["at"]    = ea;
      serializeJson(doc, body);
      sendJson(cli, 400, "Bad Request", body);
    }
    return;
  }
  if (r.method == "POST" && r.path == "/api/reset") {
    String em;
    if (pagesConfigResetToDefaults(em)) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      serializeJson(doc, body);
      sendJson(cli, 500, "Internal Server Error", body);
    }
    return;
  }
  if (r.method == "POST" && r.path == "/api/cloud/push") {
    String pages;
    pagesConfigSerialize(pages);
    CloudResult cr = cloudPush(pages);
    if (cr.ok) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]     = false;
      doc["error"]  = cr.body.length() ? cr.body : String("transport error");
      doc["status"] = cr.httpStatus;
      serializeJson(doc, body);
      sendJson(cli, 502, "Bad Gateway", body);
    }
    return;
  }
  // Restore the latest snapshot — back-compat shortcut over the picker.
  if (r.method == "POST" && r.path == "/api/cloud/restore") {
    CloudResult cr = cloudRestore();
    if (cr.httpStatus == 404) {
      sendJson(cli, 404, "Not Found",
               String("{\"ok\":false,\"error\":\"no cloud backup yet\"}"));
      return;
    }
    if (!cr.ok) {
      String body;
      JsonDocument doc;
      doc["ok"]     = false;
      doc["error"]  = cr.body.length() ? cr.body : String("transport error");
      doc["status"] = cr.httpStatus;
      serializeJson(doc, body);
      sendJson(cli, 502, "Bad Gateway", body);
      return;
    }
    String em, ea;
    if (pagesConfigApply(cr.body.c_str(), cr.body.length(), em, ea)) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      doc["at"]    = ea;
      serializeJson(doc, body);
      sendJson(cli, 400, "Bad Request", body);
    }
    return;
  }
  // Snapshot list — proxied verbatim to the editor UI's picker.
  if (r.method == "GET" && r.path == "/api/cloud/list") {
    CloudResult cr = cloudListBackups();
    if (!cr.ok) {
      String body;
      JsonDocument doc;
      doc["ok"]     = false;
      doc["error"]  = cr.body.length() ? cr.body : String("transport error");
      doc["status"] = cr.httpStatus;
      serializeJson(doc, body);
      sendJson(cli, 502, "Bad Gateway", body);
      return;
    }
    sendJson(cli, 200, "OK", cr.body);
    return;
  }
  // Restore a specific snapshot by index. Body: {"idx": <int>}.
  if (r.method == "POST" && r.path == "/api/cloud/restore-at") {
    JsonDocument req;
    DeserializationError perr = deserializeJson(req, r.body);
    if (perr || !req["idx"].is<int>()) {
      sendJson(cli, 400, "Bad Request",
               String("{\"ok\":false,\"error\":\"missing or non-int idx\"}"));
      return;
    }
    int idx = req["idx"].as<int>();
    CloudResult cr = cloudRestoreAt(idx);
    if (cr.httpStatus == 404) {
      sendJson(cli, 404, "Not Found",
               String("{\"ok\":false,\"error\":\"snapshot not found\"}"));
      return;
    }
    if (!cr.ok) {
      String body;
      JsonDocument doc;
      doc["ok"]     = false;
      doc["error"]  = cr.body.length() ? cr.body : String("transport error");
      doc["status"] = cr.httpStatus;
      serializeJson(doc, body);
      sendJson(cli, 502, "Bad Gateway", body);
      return;
    }
    String em, ea;
    if (pagesConfigApply(cr.body.c_str(), cr.body.length(), em, ea)) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      doc["at"]    = ea;
      serializeJson(doc, body);
      sendJson(cli, 400, "Bad Request", body);
    }
    return;
  }
  send404(cli);
}

void editorServerTick() {
  if (!running) return;
  WiFiClient cli = server.available();
  if (!cli) return;
  Req r;
  if (!readRequest(cli, r)) {
    // Best-effort: send 400 if anything is still readable.
    sendStatus(cli, 400, "Bad Request", "text/plain", String("bad request\n"));
    cli.flush();
    cli.stop();
    return;
  }
  if (r.contentLen > MAX_BODY) {
    send413(cli);
    cli.flush();
    cli.stop();
    return;
  }
  dispatch(cli, r);
  cli.flush();
  cli.stop();
}
