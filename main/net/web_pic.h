// F10/F11: the web side of the SSTV and WeFax pictures and the NavTex messages.
#pragma once
#include "cJSON.h"
#include "esp_http_server.h"

esp_err_t web_pic_get_handler(httpd_req_t *req);     // GET /api/pic?k=sstv|wefax[&name=]
esp_err_t web_pic_upload_handler(httpd_req_t *req);  // POST /api/pic_upload, a BMP to send

// The "sstv", "wefax" and "navtex" actions, all but SSTV transmit: act on what
// root asks and answer with the state.
esp_err_t web_pic_cmd(httpd_req_t *req, const char *action, const cJSON *root);
