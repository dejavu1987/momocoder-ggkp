#ifndef CLOUDSYNC_H
#define CLOUDSYNC_H

#include <Arduino.h>

// Outbound HTTPS push/restore for the on-device editor's cloud backup
// feature. Both calls assume Wi-Fi STA is already up (caller is the
// editor running at Page::Editor) — no associate cycle here.
//
// httpStatus is the HTTP response code on transport success, or
//   -1 = TLS connect failed
//   -2 = read timeout
//   -3 = malformed status line
//   -4 = pre-condition failed (e.g. token missing)
struct CloudResult {
  bool   ok;        // true iff httpStatus is 2xx
  int    httpStatus;
  String body;      // response body verbatim (max ~16 KB)
};

// PUT /api/pages-backup with the given JSON body. Returns ok=true on 2xx.
CloudResult cloudPush(const String& pagesJson);

// GET /api/pages-backup. On 2xx, body holds the stored pages.json. On
// 404, ok=false and body is empty.
CloudResult cloudRestore();

#endif // CLOUDSYNC_H
