#pragma once

#include "../simple-circuits-s3-robot/robot.h"
#include "application.h"
#include "board.h"
#include "camera.h"
#include "config.h"
#include "display.h"
#include "esp_camera.h"
#include "jpg/image_to_jpeg.h"
#include "system_info.h"

#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <esp_log.h>
#include <cJSON.h>
#include <wifi_manager.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>

class CameraWebServer {
public:
    bool Start(Camera* camera, Robot* robot) {
        std::lock_guard<std::mutex> lock(server_mutex_);
        camera_ = camera;
        robot_ = robot;
        if (server_ != nullptr) {
            return true;
        }
        if (WifiManager::GetInstance().IsConfigMode()) {
            return false;
        }

        httpd_config_t config = HTTPD_DEFAULT_CONFIG();
        config.server_port = 80;
        config.ctrl_port = 32769;
        config.max_uri_handlers = 8;
        config.max_open_sockets = 7;
        config.stack_size = 8192;
        config.lru_purge_enable = true;
        config.recv_wait_timeout = 15;
        config.send_wait_timeout = 15;

        if (httpd_start(&server_, &config) != ESP_OK) {
            ESP_LOGE(kTag, "Failed to start camera web dashboard on port 80");
            server_ = nullptr;
            return false;
        }

        const httpd_uri_t routes[] = {
            {.uri = "/", .method = HTTP_GET, .handler = HandleIndex, .user_ctx = this},
            {.uri = "/capture", .method = HTTP_GET, .handler = HandleCapture, .user_ctx = this},
            {.uri = "/api/status", .method = HTTP_GET, .handler = HandleStatus, .user_ctx = this},
            {.uri = "/api/analyze",
             .method = HTTP_POST,
             .handler = HandleAnalyze,
             .user_ctx = this},
            {.uri = "/api/ask_robot",
             .method = HTTP_POST,
             .handler = HandleAskRobot,
             .user_ctx = this},
            {.uri = "/api/robot",
             .method = HTTP_POST,
             .handler = HandleRobotControl,
             .user_ctx = this},
        };
        for (const auto& route : routes) {
            httpd_register_uri_handler(server_, &route);
        }

        ESP_LOGI(kTag, "Camera Web Dashboard running at: http://%s/",
                 WifiManager::GetInstance().GetIpAddress().c_str());
        return true;
    }

    void Stop() {
        std::lock_guard<std::mutex> lock(server_mutex_);
        if (server_ != nullptr) {
            httpd_stop(server_);
            server_ = nullptr;
            ESP_LOGI(kTag, "Camera Web Dashboard stopped");
        }
    }

private:
    static constexpr const char* kTag = "CameraWeb";
    httpd_handle_t server_ = nullptr;
    Camera* camera_ = nullptr;
    Robot* robot_ = nullptr;
    std::mutex server_mutex_;
    std::mutex camera_mutex_;

    static void SendJson(httpd_req_t* req, const cJSON* obj, const char* status = HTTPD_200) {
        char* text = cJSON_PrintUnformatted(obj);
        httpd_resp_set_status(req, status);
        httpd_resp_set_type(req, "application/json");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        if (text != nullptr) {
            httpd_resp_send(req, text, HTTPD_RESP_USE_STRLEN);
            cJSON_free(text);
        } else {
            httpd_resp_sendstr(req, "{\"ok\":false,\"error\":\"oom\"}");
        }
    }

    static std::string ReadBody(httpd_req_t* req, size_t max_bytes = 2048) {
        if (req->content_len <= 0 || req->content_len > max_bytes) {
            return {};
        }
        std::string body(req->content_len, '\0');
        size_t received = 0;
        while (received < body.size()) {
            int ret = httpd_req_recv(req, body.data() + received, body.size() - received);
            if (ret <= 0) {
                return {};
            }
            received += static_cast<size_t>(ret);
        }
        return body;
    }

    static std::string ReadQuestionFromRequest(
        httpd_req_t* req, const std::string& fallback =
                              "What is in this image? Answer concisely (example: It's an apple).") {
        std::string body = ReadBody(req);
        if (!body.empty()) {
            cJSON* root = cJSON_ParseWithLength(body.data(), body.size());
            if (root != nullptr) {
                cJSON* q = cJSON_GetObjectItemCaseSensitive(root, "question");
                std::string result =
                    (cJSON_IsString(q) && q->valuestring[0] != '\0') ? q->valuestring : fallback;
                cJSON_Delete(root);
                return result;
            }
        }
        return fallback;
    }

    static esp_err_t HandleIndex(httpd_req_t* req) {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        return httpd_resp_send(req, kDashboardHtml, HTTPD_RESP_USE_STRLEN);
    }

    static esp_err_t HandleCapture(httpd_req_t* req) {
        auto* self = static_cast<CameraWebServer*>(req->user_ctx);
        std::lock_guard<std::mutex> lock(self->camera_mutex_);

        camera_fb_t* fb = esp_camera_fb_get();
        if (fb == nullptr) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camera capture failed");
            return ESP_FAIL;
        }

        uint8_t* jpeg_buf = nullptr;
        size_t jpeg_len = 0;
        bool encoded = false;

        if (fb->format == PIXFORMAT_JPEG) {
            httpd_resp_set_type(req, "image/jpeg");
            httpd_resp_set_hdr(req, "Cache-Control", "no-store");
            esp_err_t res = httpd_resp_send(req, reinterpret_cast<const char*>(fb->buf), fb->len);
            esp_camera_fb_return(fb);
            return res;
        }

        if (fb->format == PIXFORMAT_RGB565) {
            uint8_t* swap_buf = static_cast<uint8_t*>(
                heap_caps_malloc(fb->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (swap_buf != nullptr) {
                const uint16_t* src = reinterpret_cast<const uint16_t*>(fb->buf);
                uint16_t* dst = reinterpret_cast<uint16_t*>(swap_buf);
                const size_t pixels = fb->width * fb->height;
                for (size_t i = 0; i < pixels; ++i) {
                    dst[i] = __builtin_bswap16(src[i]);
                }
                const uint16_t width = fb->width;
                const uint16_t height = fb->height;
                const size_t len = fb->len;
                esp_camera_fb_return(fb);
                fb = nullptr;
                encoded = image_to_jpeg(swap_buf, len, width, height, V4L2_PIX_FMT_RGB565, 80,
                                        &jpeg_buf, &jpeg_len);
                heap_caps_free(swap_buf);
            }
        } else {
            encoded = image_to_jpeg(fb->buf, fb->len, fb->width, fb->height, V4L2_PIX_FMT_YUYV, 80,
                                    &jpeg_buf, &jpeg_len);
        }

        if (fb != nullptr) {
            esp_camera_fb_return(fb);
        }
        if (!encoded || jpeg_buf == nullptr || jpeg_len == 0) {
            free(jpeg_buf);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "JPEG encode failed");
            return ESP_FAIL;
        }

        httpd_resp_set_type(req, "image/jpeg");
        httpd_resp_set_hdr(req, "Cache-Control", "no-store");
        esp_err_t res = httpd_resp_send(req, reinterpret_cast<const char*>(jpeg_buf), jpeg_len);
        free(jpeg_buf);
        return res;
    }

    static esp_err_t HandleStatus(httpd_req_t* req) {
        auto* self = static_cast<CameraWebServer*>(req->user_ctx);
        auto& wifi = WifiManager::GetInstance();

        cJSON* root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddStringToObject(root, "ssid", wifi.GetSsid().c_str());
        cJSON_AddStringToObject(root, "ip", wifi.GetIpAddress().c_str());
        cJSON_AddNumberToObject(root, "rssi", wifi.GetRssi());
        cJSON_AddNumberToObject(root, "front_gpio", gpio_get_level(ROBOT_FRONT_SENSOR_GPIO));
        cJSON_AddBoolToObject(
            root, "obstacle",
            gpio_get_level(ROBOT_FRONT_SENSOR_GPIO) == ROBOT_FRONT_DETECTED_LEVEL);
        cJSON_AddBoolToObject(root, "roaming", self->robot_ ? self->robot_->IsRoaming() : false);
        cJSON_AddNumberToObject(root, "free_sram", SystemInfo::GetFreeHeapSize());
        cJSON_AddNumberToObject(root, "device_state",
                                static_cast<int>(Application::GetInstance().GetDeviceState()));
        SendJson(req, root);
        cJSON_Delete(root);
        return ESP_OK;
    }

    static esp_err_t HandleAnalyze(httpd_req_t* req) {
        auto* self = static_cast<CameraWebServer*>(req->user_ctx);
        const std::string question = ReadQuestionFromRequest(req);

        cJSON* root = cJSON_CreateObject();
        if (self->camera_ == nullptr) {
            cJSON_AddBoolToObject(root, "ok", false);
            cJSON_AddStringToObject(root, "error", "Camera unavailable");
            SendJson(req, root, HTTPD_500);
            cJSON_Delete(root);
            return ESP_OK;
        }

        std::lock_guard<std::mutex> lock(self->camera_mutex_);
        if (!self->camera_->Capture()) {
            cJSON_AddBoolToObject(root, "ok", false);
            cJSON_AddStringToObject(root, "error", "Failed to capture image from OV3660");
            SendJson(req, root, HTTPD_500);
            cJSON_Delete(root);
            return ESP_OK;
        }

        auto result = self->camera_->Explain(question);
        if (!result) {
            cJSON_AddBoolToObject(root, "ok", false);
            cJSON_AddBoolToObject(root, "need_vision_url", true);
            const std::string err = result.error();
            if (err.find("not set") != std::string::npos) {
                cJSON_AddStringToObject(
                    root, "error",
                    "XiaoZhi Vision URL not received yet. First click 'Speak via Robot' (or ask "
                    "XiaoZhi via voice once) so it activates Vision, OR open Settings below and "
                    "paste a Gemini API key.");
            } else {
                cJSON_AddStringToObject(root, "error", err.c_str());
            }
            SendJson(req, root);
            cJSON_Delete(root);
            return ESP_OK;
        }

        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddStringToObject(root, "raw", result->c_str());
        SendJson(req, root);
        cJSON_Delete(root);
        return ESP_OK;
    }

    static esp_err_t HandleAskRobot(httpd_req_t* req) {
        const std::string question = ReadQuestionFromRequest(
            req, "Use the camera tool to look at what is in front of you and tell me what it is.");
        auto& app = Application::GetInstance();
        app.WakeWordInvoke(question);

        cJSON* root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddStringToObject(root, "sent", question.c_str());
        SendJson(req, root);
        cJSON_Delete(root);
        return ESP_OK;
    }

    static esp_err_t HandleRobotControl(httpd_req_t* req) {
        auto* self = static_cast<CameraWebServer*>(req->user_ctx);
        std::string body = ReadBody(req, 256);
        std::string cmd = "toggle";
        if (!body.empty()) {
            cJSON* parsed = cJSON_ParseWithLength(body.data(), body.size());
            if (parsed != nullptr) {
                cJSON* c = cJSON_GetObjectItemCaseSensitive(parsed, "cmd");
                if (cJSON_IsString(c)) {
                    cmd = c->valuestring;
                }
                cJSON_Delete(parsed);
            }
        }
        bool roaming = false;
        if (self->robot_ != nullptr) {
            if (cmd == "start") {
                roaming = self->robot_->SetRoaming(true);
            } else if (cmd == "stop") {
                roaming = self->robot_->SetRoaming(false);
            } else {
                roaming = self->robot_->ToggleRoaming();
            }
        }
        cJSON* root = cJSON_CreateObject();
        cJSON_AddBoolToObject(root, "ok", true);
        cJSON_AddBoolToObject(root, "roaming", roaming);
        SendJson(req, root);
        cJSON_Delete(root);
        return ESP_OK;
    }

    static constexpr const char* kDashboardHtml = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Jolly S3-CAM AI Vision Dashboard</title>
<style>
:root{--bg:#0b1120;--card:#131c31;--line:#24324d;--fg:#e2e8f0;--muted:#94a3b8;--acc:#38bdf8;--ok:#22c55e;--warn:#f59e0b;--err:#ef4444}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--fg);font-family:system-ui,-apple-system,Segoe UI,Roboto,sans-serif;padding:16px}
.wrap{max-width:960px;margin:0 auto;display:grid;gap:14px}
.hdr{display:flex;flex-wrap:wrap;justify-content:space-between;align-items:center;gap:8px}
h1{font-size:1.25rem;margin:0}
.badges{display:flex;flex-wrap:wrap;gap:6px}
.badge{background:var(--card);border:1px solid var(--line);border-radius:999px;padding:4px 10px;font-size:.8rem;color:var(--muted)}
.badge b{color:var(--fg)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(300px,1fr));gap:14px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:14px;display:flex;flex-direction:column;gap:12px}
.cambox{background:#060a14;border-radius:10px;overflow:hidden;aspect-ratio:4/3;display:flex;align-items:center;justify-content:center;border:1px solid var(--line)}
.cambox img{width:100%;height:100%;object-fit:contain;display:block}
.row{display:flex;flex-wrap:wrap;gap:8px;align-items:center}
button,select,input,textarea{font:inherit;border-radius:10px;border:1px solid var(--line);background:#0f172a;color:var(--fg);padding:9px 12px}
button{cursor:pointer;font-weight:600;background:#1e293b}
button.primary{background:linear-gradient(135deg,#0284c7,#2563eb);border-color:#38bdf8;color:#fff}
button.good{background:#15803d;border-color:#22c55e;color:#fff}
button.bad{background:#b91c1c;border-color:#ef4444;color:#fff}
button:disabled{opacity:.55;cursor:wait}
input,textarea,select{width:100%}
.chips{display:flex;flex-wrap:wrap;gap:6px}
.chip{font-size:.78rem;padding:5px 9px;border-radius:999px}
.ans{background:#091020;border:1px solid var(--line);border-radius:12px;padding:14px;min-height:96px;white-space:pre-wrap;line-height:1.45;font-size:1.05rem}
.ans.ready{border-color:var(--acc)}
.muted{color:var(--muted);font-size:.82rem}
details{border-top:1px solid var(--line);padding-top:10px}
summary{cursor:pointer;color:var(--muted);font-size:.86rem}
</style>
</head>
<body>
<div class="wrap">
  <div class="hdr">
    <h1>Jolly ESP32-S3 CAM Dashboard</h1>
    <div class="badges">
      <span class="badge">Wi-Fi: <b id="bWifi">...</b></span>
      <span class="badge">IR (GPIO39): <b id="bIr">...</b></span>
      <span class="badge">Motors: <b id="bMotor">...</b></span>
    </div>
  </div>

  <div class="grid">
    <div class="card">
      <div class="cambox"><img id="camImg" alt="Camera preview"></div>
      <div class="row">
        <button id="btnSnap" onclick="snap()">Capture Photo</button>
        <button id="btnLive" onclick="toggleLive()">Live: OFF</button>
        <button class="good" onclick="robotCmd('start')">Start Motor</button>
        <button class="bad" onclick="robotCmd('stop')">Stop Motor</button>
      </div>
      <div class="muted" id="camMeta">Ready to capture from OV3660.</div>
    </div>

    <div class="card">
      <label class="muted" for="q">Question for AI Vision</label>
      <textarea id="q" rows="2">What is in front of the camera? Answer briefly like: It's an apple.</textarea>
      <div class="chips">
        <button class="chip" onclick="setQ(&quot;What is this object? Reply in one short sentence like: It's an apple.&quot;)">Identify Object</button>
        <button class="chip" onclick="setQ(&quot;Read any visible text in this image.&quot;)">Read Text</button>
        <button class="chip" onclick="setQ(&quot;Describe what you see in detail.&quot;)">Describe</button>
        <button class="chip" onclick="setQ(&quot;ছবিতে কী দেখা যাচ্ছে তা সংক্ষেপে বাংলায় বলো।&quot;)">বাংলায়</button>
      </div>

      <div class="row">
        <button id="btnAnalyze" class="primary" onclick="captureAndAnalyze()">Capture &amp; Analyze</button>
        <button onclick="askRobot()">Speak via Robot</button>
        <button onclick="speakBrowser()">Speak in Browser</button>
      </div>

      <div class="ans" id="ansBox">Click "Capture &amp; Analyze" to take a photo and detect what is in front of the camera.</div>

      <details>
        <summary>Vision Engine Settings (XiaoZhi / Optional Gemini API Key)</summary>
        <div style="display:grid;gap:8px;margin-top:10px">
          <label class="muted">Analysis Mode</label>
          <select id="mode" onchange="saveCfg()">
            <option value="auto">Auto (XiaoZhi Vision first, Gemini Key fallback)</option>
            <option value="xiaozhi">XiaoZhi Vision Only (/api/analyze)</option>
            <option value="gemini">Browser Gemini Vision API</option>
          </select>
          <label class="muted">Optional Gemini API Key (saved only in this browser)</label>
          <input id="gKey" type="password" placeholder="AIza... (optional fallback if XiaoZhi vision URL is inactive)" oninput="saveCfg()">
          <label class="row muted"><input id="autoSpeak" type="checkbox" style="width:auto" onchange="saveCfg()"> Auto speak answer in browser</label>
        </div>
      </details>
    </div>
  </div>
</div>

<script>
const $=id=>document.getElementById(id);
let liveTimer=null, lastBlob=null;

function loadCfg(){
  $('mode').value=localStorage.getItem('j_mode')||'auto';
  $('gKey').value=localStorage.getItem('j_gkey')||'';
  $('autoSpeak').checked=localStorage.getItem('j_speak')==='1';
}
function saveCfg(){
  localStorage.setItem('j_mode',$('mode').value);
  localStorage.setItem('j_gkey',$('gKey').value.trim());
  localStorage.setItem('j_speak',$('autoSpeak').checked?'1':'0');
}
function setQ(t){$('q').value=t;}

async function snap(){
  const t0=Date.now();
  const res=await fetch('/capture?t='+t0,{cache:'no-store'});
  if(!res.ok) throw new Error('Camera capture failed ('+res.status+')');
  const blob=await res.blob();
  lastBlob=blob;
  if($('camImg').dataset.url) URL.revokeObjectURL($('camImg').dataset.url);
  const url=URL.createObjectURL(blob);
  $('camImg').dataset.url=url;
  $('camImg').src=url;
  $('camMeta').textContent='Captured '+Math.round(blob.size/1024)+' KB in '+(Date.now()-t0)+' ms';
  return blob;
}

function toggleLive(){
  if(liveTimer){
    clearInterval(liveTimer); liveTimer=null;
    $('btnLive').textContent='Live: OFF';
  }else{
    $('btnLive').textContent='Live: ON';
    snap().catch(()=>{});
    liveTimer=setInterval(()=>{snap().catch(()=>{});},1200);
  }
}

function parseXiaoZhiAnswer(raw){
  try{
    const j=JSON.parse(raw);
    return j.text||j.answer||j.result||j.message||JSON.stringify(j);
  }catch(_){return raw;}
}

function blobToBase64(blob){
  return new Promise((res,rej)=>{
    const r=new FileReader();
    r.onload=()=>res(r.result.split(',')[1]);
    r.onerror=rej;
    r.readAsDataURL(blob);
  });
}

async function analyzeWithGemini(blob,question,key){
  const b64=await blobToBase64(blob);
  const url='https://generativelanguage.googleapis.com/v1beta/models/gemini-2.5-flash:generateContent?key='+encodeURIComponent(key);
  const res=await fetch(url,{
    method:'POST',
    headers:{'Content-Type':'application/json'},
    body:JSON.stringify({contents:[{parts:[{text:question},{inline_data:{mime_type:'image/jpeg',data:b64}}]}]})
  });
  const data=await res.json();
  if(!res.ok) throw new Error(data.error?.message||'Gemini API error '+res.status);
  const txt=data.candidates?.[0]?.content?.parts?.map(p=>p.text||'').join('').trim();
  return txt||'No answer returned';
}

function speakBrowser(text){
  const msg=text||$('ansBox').textContent;
  if(!msg||!window.speechSynthesis) return;
  speechSynthesis.cancel();
  speechSynthesis.speak(new SpeechSynthesisUtterance(msg));
}

async function captureAndAnalyze(){
  const btn=$('btnAnalyze'), box=$('ansBox');
  btn.disabled=true;
  box.className='ans';
  box.textContent='Taking picture & analyzing...';
  try{
    const blob=await snap();
    const question=$('q').value.trim()||'What is this?';
    const mode=$('mode').value;
    const key=$('gKey').value.trim();
    let answer='';

    if(mode==='gemini'){
      if(!key) throw new Error('Enter a Gemini API Key in Vision Engine Settings below.');
      answer=await analyzeWithGemini(blob,question,key);
    }else{
      const r=await fetch('/api/analyze',{
        method:'POST',
        headers:{'Content-Type':'application/json'},
        body:JSON.stringify({question})
      });
      const d=await r.json();
      if(d.ok){
        answer=parseXiaoZhiAnswer(d.raw||'');
      }else if(mode==='auto' && key){
        answer=await analyzeWithGemini(blob,question,key);
      }else{
        throw new Error(d.error||'Vision failed');
      }
    }
    box.className='ans ready';
    box.textContent=answer;
    if($('autoSpeak').checked) speakBrowser(answer);
  }catch(err){
    box.className='ans';
    box.textContent='Error: '+err.message;
  }finally{
    btn.disabled=false;
  }
}

async function askRobot(){
  const question='Use the camera to see what is in front of you and answer: '+($('q').value.trim()||'What is it?');
  $('ansBox').textContent='Asking XiaoZhi robot to look and speak...';
  const r=await fetch('/api/ask_robot',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({question})});
  const d=await r.json();
  $('ansBox').textContent=d.ok?'Sent to XiaoZhi robot speaker!':'Error: '+(d.error||'Failed');
}

async function robotCmd(cmd){
  await fetch('/api/robot',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({cmd})});
  refreshStatus();
}

async function refreshStatus(){
  try{
    const r=await fetch('/api/status',{cache:'no-store'});
    const d=await r.json();
    $('bWifi').textContent=(d.ssid||'WiFi')+' ('+d.ip+')';
    $('bIr').textContent=d.obstacle?'OBSTACLE (0)':'Clear (1)';
    $('bMotor').textContent=d.roaming?'ON':'OFF';
  }catch(_){}
}

loadCfg();
snap().catch(()=>{});
refreshStatus();
setInterval(refreshStatus,2500);
</script>
</body>
</html>)HTML";
};
