#include <Arduino.h>
#include <AnimatedGIF.h>
#include <DNSServer.h>
#include <LittleFS.h>
#include <LovyanGFX.hpp>
#include <WebServer.h>
#include <WiFi.h>

#include <ctype.h>

namespace {

constexpr char AP_SSID[] = u8"Miray'ın charm'ı";
const IPAddress AP_IP(192, 168, 4, 1);
constexpr uint16_t HTTP_PORT = 80;
constexpr uint8_t PIN_MOSI = 7;
constexpr uint8_t PIN_SCLK = 6;
constexpr uint8_t PIN_CS = 4;
constexpr uint8_t PIN_DC = 3;
constexpr uint8_t PIN_RST = 2;
constexpr int DISPLAY_WIDTH = 240;
constexpr int DISPLAY_HEIGHT = 240;
constexpr uint16_t EYE_COLOR = 0xC01F;
constexpr uint32_t EXPRESSION_INTERVAL_MS = 300000;
constexpr uint32_t PLAYBACK_STALL_TIMEOUT_MS = 15000;
constexpr uint8_t FACE_AUTO = 0;
constexpr uint8_t FACE_SMILE = 1;
constexpr uint8_t FACE_CURIOUS = 2;
constexpr uint8_t FACE_WINK = 3;
constexpr uint8_t FACE_ANGRY = 4;
constexpr int STATUS_OK = 200;
constexpr int STATUS_CREATED = 201;
constexpr int STATUS_FOUND = 302;
constexpr int STATUS_BAD_REQUEST = 400;
constexpr int STATUS_NOT_FOUND = 404;
constexpr int STATUS_CONFLICT = 409;
constexpr int STATUS_INTERNAL_ERROR = 500;
constexpr int STATUS_UNAVAILABLE = 503;
constexpr int STATUS_STORAGE_FULL = 507;

class GifDisplay : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01 _panel;
  lgfx::Bus_SPI _bus;

 public:
  GifDisplay() {
    auto busConfig = _bus.config();
    busConfig.spi_host = SPI2_HOST;
    busConfig.spi_mode = 0;
    busConfig.freq_write = 40000000;
    busConfig.freq_read = 16000000;
    busConfig.spi_3wire = true;
    busConfig.use_lock = true;
    busConfig.pin_sclk = PIN_SCLK;
    busConfig.pin_mosi = PIN_MOSI;
    busConfig.pin_miso = -1;
    busConfig.pin_dc = PIN_DC;
    _bus.config(busConfig);
    _panel.setBus(&_bus);

    auto panelConfig = _panel.config();
    panelConfig.pin_cs = PIN_CS;
    panelConfig.pin_rst = PIN_RST;
    panelConfig.pin_busy = -1;
    panelConfig.memory_width = DISPLAY_WIDTH;
    panelConfig.memory_height = DISPLAY_HEIGHT;
    panelConfig.panel_width = DISPLAY_WIDTH;
    panelConfig.panel_height = DISPLAY_HEIGHT;
    panelConfig.offset_x = 0;
    panelConfig.offset_y = 0;
    panelConfig.invert = true;
    _panel.config(panelConfig);
    setPanel(&_panel);
  }
};

GifDisplay display;
AnimatedGIF gif;
WebServer server(HTTP_PORT);
DNSServer dnsServer;

SemaphoreHandle_t stateMutex = nullptr;
SemaphoreHandle_t fsMutex = nullptr;
String selectedGif;
String playingGif;
bool eyesMode = false;
uint8_t faceSetting = FACE_AUTO;
uint32_t eyeExpressionRequests = 0;
uint32_t displayRecoveryRequests = 0;
bool fsReady = false;
volatile int32_t gifLastReadStart = -1;
volatile int32_t gifLastReadEnd = -1;
volatile int32_t gifLastDrawRow = -1;
volatile uint32_t playbackHeartbeatMs = 0;
volatile bool playbackTaskStarted = false;

File uploadFile;
String uploadPath;
String uploadName;
String uploadError;
int uploadErrorCode = STATUS_BAD_REQUEST;
size_t uploadBytes = 0;
bool uploadFailed = false;
bool uploadCreated = false;
volatile bool uploadInProgress = false;
constexpr char UPLOAD_TEMP_PATH[] = "/.upload.tmp";
constexpr char UPLOAD_BACKUP_PATH[] = "/.upload-previous.tmp";

const char INDEX_HTML[] PROGMEM = R"HTML(
<!doctype html>
<html lang="tr">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <meta name="theme-color" content="#111827">
  <title>ESP32 GIF Display</title>
  <style>
    :root{color-scheme:dark;--bg:#0b1020;--card:#151d31;--muted:#aab5ca;--accent:#8b7cff;--line:#28334c}
    *{box-sizing:border-box}body{margin:0;background:radial-gradient(ellipse at top,#1c2540,var(--bg) 60%);color:#f5f7ff;font:16px/1.5 system-ui,sans-serif;min-height:100vh}
    main{width:min(720px,100%);margin:auto;padding:28px 18px 48px}header{margin-bottom:22px}h1{font-size:clamp(1.7rem,6vw,2.4rem);margin:0 0 5px;letter-spacing:-.04em}p{color:var(--muted);margin:0}
    .card{background:rgba(21,29,49,.94);border:1px solid var(--line);border-radius:18px;padding:20px;margin-top:16px;box-shadow:0 16px 40px #0002}
    h2{font-size:1.05rem;margin:0 0 14px}.drop{display:block;text-align:center;padding:28px 14px;border:1.5px dashed #596581;border-radius:14px;cursor:pointer;transition:.15s}
    .drop.over{border-color:var(--accent);background:#8b7cff18}.drop strong{display:block;margin-bottom:4px}.drop small,.hint{color:var(--muted)}
    input[type=file]{position:absolute;width:1px;height:1px;opacity:0;pointer-events:none}
    button{font:inherit;color:#fff;background:#293550;border:1px solid #3a4968;border-radius:10px;padding:9px 13px;cursor:pointer}
    button:hover{border-color:var(--accent)}button.primary{background:var(--accent);border-color:var(--accent);font-weight:650}button.danger{color:#ffb4b4}
    .actions{display:flex;gap:9px;justify-content:center;flex-wrap:wrap;margin-top:14px}.list{display:grid;gap:9px}
    .file{display:flex;align-items:center;gap:12px;padding:12px;border:1px solid var(--line);border-radius:12px;min-width:0}
    .file-info{flex:1;min-width:0}.file-name{overflow-wrap:anywhere;font-weight:600}.size{font-size:.87rem;color:var(--muted)}.badge{font-size:.75rem;color:#c9c1ff;margin-left:6px}
    .file-actions{display:flex;gap:7px;flex-shrink:0}.empty{padding:10px 0;color:var(--muted)}#message{min-height:1.5em;margin-top:12px;color:#c9c1ff}.status{font-size:.9rem}
    select{font:inherit;color:#fff;background:#293550;border:1px solid #3a4968;border-radius:10px;padding:9px 13px}
    .crop-preview{display:block;width:min(100%,360px);height:auto;aspect-ratio:1;margin:14px auto;border:1px solid #596581;border-radius:12px;touch-action:none;cursor:grab;background:#080b12}
    .crop-preview:active{cursor:grabbing}.crop-controls{display:grid;gap:10px}.crop-controls label{display:grid;gap:5px}.crop-controls input[type=range]{width:100%}.crop-note{text-align:center}
    @media(max-width:500px){main{padding:20px 13px 36px}.card{padding:16px}.file{align-items:flex-start}.file-actions{flex-direction:column}.file-actions button{padding:7px 9px}}
  </style>
</head>
<body>
<main>
  <header><h1>ESP32 GIF Display</h1><p>GIF'lerini yükle, seç ve yuvarlak ekranda oynat.</p></header>
  <section class="card">
    <h2>GIF, fotoğraf veya video yükle</h2>
    <label class="drop" id="drop">
      <strong>Dosyaları buraya sürükle</strong><small>Bir GIF, fotoğraf veya video seç</small>
      <input id="picker" type="file" accept=".gif,.jpg,.jpeg,.png,.webp,.mp4,.webm,.mov,image/gif,image/jpeg,image/png,image/webp,video/mp4,video/webm,video/quicktime">
    </label>
    <p class="hint">Seçilen medya tarayıcıda kırpılır ve 240×240 GIF'e dönüştürülür. Videoda 5 saniyelik bölüm seçilebilir; ses aktarılmaz.</p>
    <div class="actions"><button id="upload" class="primary" type="button">Seçilenleri yükle</button></div>
    <div id="message" role="status" aria-live="polite"></div>
  </section>
  <section id="cropPanel" class="card" hidden>
    <h2>240×240 kırpma alanı</h2>
    <p class="hint crop-note">Görseli sürükleyerek konumu seç, yakınlaştırma çubuğuyla ölçeği ayarla.</p>
    <canvas id="cropPreview" class="crop-preview" width="240" height="240" aria-label="Kırpılacak 240x240 alan"></canvas>
    <div class="crop-controls">
      <label for="cropZoom">Yakınlaştırma <input id="cropZoom" type="range" min="1" max="3" step="0.01" value="1"></label>
      <div id="videoControls" hidden>
        <label for="videoStart">5 saniyelik bölümün başlangıcı <input id="videoStart" type="range" min="0" max="0" step="0.1" value="0"></label>
        <p id="videoWindow" class="hint crop-note"></p>
      </div>
    </div>
  </section>
  <section class="card">
    <h2>Ekran ve yüz modu</h2>
    <p class="hint">Otomatik mod tatlı ifadeleri 5 dakikada bir değiştirir. İfade seçiminiz yeniden başlatmalarda korunur.</p>
    <div class="actions">
      <select id="displayMode" aria-label="Ekran modu">
        <option value="gif">GIF oynatma</option>
        <option value="eyes">Bekleme Ekranı (Tatlı İki Göz)</option>
      </select>
      <button id="applyMode" class="primary" type="button">Modu kaydet</button>
    </div>
    <div class="actions">
      <select id="faceExpression" aria-label="Yüz ifadesi">
        <option value="auto">Otomatik (Tatlı İfadeler)</option>
        <option value="smile">Tatlı Gülüş</option>
        <option value="curious">Meraklı / Şaşkın</option>
        <option value="wink">Sevimli Kırpma / Neşeli</option>
        <option value="angry">Kızgın Yüz</option>
      </select>
      <button id="saveFaceExpression" class="primary" type="button">Yüz ifadesini kaydet</button>
      <button id="nextExpression" type="button">Sıradaki tatlı ifadeyi göster</button>
    </div>
  </section>
  <section class="card">
    <h2>Yüklü GIF</h2>
    <p class="hint">Yeni yükleme önceki medya/GIF dosyalarını temizler; yalnızca son dosya tutulur.</p>
    <div class="actions" style="justify-content:flex-start;margin:0 0 14px"><button id="stop" type="button">Oynatmayı durdur</button></div>
    <div id="files" class="list"><div class="empty">Dosyalar yükleniyor…</div></div>
  </section>
  <section class="card status"><strong>Wi-Fi:</strong> ESP32-GIF-Display &nbsp;·&nbsp; <strong>Adres:</strong> 192.168.4.1</section>
</main>
<script>
const picker=document.querySelector('#picker'),drop=document.querySelector('#drop'),message=document.querySelector('#message'),filesBox=document.querySelector('#files');
const displayMode=document.querySelector('#displayMode'),faceExpression=document.querySelector('#faceExpression'),nextExpressionButton=document.querySelector('#nextExpression');
const cropPanel=document.querySelector('#cropPanel'),cropPreview=document.querySelector('#cropPreview'),cropZoom=document.querySelector('#cropZoom');
const videoControls=document.querySelector('#videoControls'),videoStart=document.querySelector('#videoStart'),videoWindow=document.querySelector('#videoWindow');
const uploadButton=document.querySelector('#upload'),previewContext=cropPreview.getContext('2d');
let chosen=null,selectedMedia=null,selectionGeneration=0,previewAnimation=0;
const cropOffset={x:0,y:0};
function say(text){message.textContent=text}
function formatSize(n){if(n<1024)return n+' B';if(n<1048576)return (n/1024).toFixed(1)+' KB';return (n/1048576).toFixed(2)+' MB'}
const GIF_WIDTH=240,GIF_HEIGHT=240,VIDEO_FPS=8,MAX_VIDEO_SECONDS=5,MAX_GIF_BYTES=1900000,MAX_GIF_FRAMES=120;
const canvas=document.createElement('canvas');
canvas.width=GIF_WIDTH;canvas.height=GIF_HEIGHT;
const canvasContext=canvas.getContext('2d',{willReadFrequently:true});
function fileExtension(name){const dot=name.lastIndexOf('.');return dot<0?'':name.slice(dot+1).toLowerCase()}
function outputGifName(name){
  const stem=name.replace(/\.[^.]+$/,'').normalize('NFKD').replace(/[\u0300-\u036f]/g,'').replace(/[^A-Za-z0-9_-]+/g,'_').replace(/^[_\.]+|[_\.]+$/g,'').slice(0,48);
  return (stem||'media')+'.gif';
}
function cropDimensions(width,height){
  if(!width||!height)throw new Error('Medya boyutları okunamadı.');
  const scale=Math.max(GIF_WIDTH/width,GIF_HEIGHT/height)*Number(cropZoom.value);
  return {width:width*scale,height:height*scale};
}
function clampCrop(width,height){
  const size=cropDimensions(width,height);
  const maxX=(size.width-GIF_WIDTH)/2,maxY=(size.height-GIF_HEIGHT)/2;
  cropOffset.x=Math.max(-maxX,Math.min(maxX,cropOffset.x));
  cropOffset.y=Math.max(-maxY,Math.min(maxY,cropOffset.y));
}
function drawCrop(source,width,height,context){
  clampCrop(width,height);
  const size=cropDimensions(width,height);
  context.fillStyle='#fff';
  context.fillRect(0,0,GIF_WIDTH,GIF_HEIGHT);
  context.drawImage(source,(GIF_WIDTH-size.width)/2+cropOffset.x,(GIF_HEIGHT-size.height)/2+cropOffset.y,size.width,size.height);
}
function frameToPixels(source,width,height){
  drawCrop(source,width,height,canvasContext);
  const rgba=canvasContext.getImageData(0,0,GIF_WIDTH,GIF_HEIGHT).data;
  const pixels=new Uint8Array(GIF_WIDTH*GIF_HEIGHT);
  for(let i=0,p=0;i<rgba.length;i+=4,p++)pixels[p]=((rgba[i]>>5)<<5)|((rgba[i+1]>>5)<<2)|(rgba[i+2]>>6);
  return pixels;
}
function renderCropPreview(){
  if(!selectedMedia)return;
  const {source,width,height}=selectedMedia;
  if(width&&height)drawCrop(source,width,height,previewContext);
}
function releaseMedia(media){
  if(!media)return;
  if(media.video){media.video.pause();media.video.removeAttribute('src');media.video.load()}
  if(media.url)URL.revokeObjectURL(media.url);
}
function clearSelection(){
  if(previewAnimation)cancelAnimationFrame(previewAnimation);
  previewAnimation=0;
  releaseMedia(selectedMedia);
  selectedMedia=null;
  cropPanel.hidden=true;
  videoControls.hidden=true;
}
function formatTime(seconds){return Number(seconds).toFixed(1)+' s'}
function updateVideoWindow(media){
  const start=Number(videoStart.value),end=Math.min(media.duration,start+media.clipDuration);
  videoWindow.textContent=formatTime(start)+' – '+formatTime(end)+' ('+formatTime(end-start)+')';
}
function previewGifFrame(media){
  if(selectedMedia!==media)return;
  renderCropPreview();
  previewAnimation=requestAnimationFrame(()=>previewGifFrame(media));
}
async function prepareSelection(file){
  const generation=++selectionGeneration;
  clearSelection();
  cropOffset.x=0;cropOffset.y=0;cropZoom.value='1';
  const ext=fileExtension(file.name),url=URL.createObjectURL(file);
  const media={file,url,kind:'',source:null,width:0,height:0,duration:0,clipDuration:0};
  selectedMedia=media;
  try{
    if(['jpg','jpeg','png','webp','gif'].includes(ext)){
      const image=new Image();
      await new Promise((resolve,reject)=>{image.onload=resolve;image.onerror=()=>reject(new Error('Görsel tarayıcıda açılamadı.'));image.src=url});
      media.kind=ext==='gif'?'gif':'image';media.source=image;media.width=image.naturalWidth;media.height=image.naturalHeight;
    }else if(['mp4','webm','mov'].includes(ext)){
      const video=document.createElement('video');video.muted=true;video.playsInline=true;video.preload='auto';
      media.video=video;media.kind='video';
      const metadata=waitForMediaEvent(video,'loadedmetadata');
      video.src=url;video.load();await metadata;
      if(!Number.isFinite(video.duration)||video.duration<=0||!video.videoWidth||!video.videoHeight)throw new Error('Video süresi veya görüntü boyutu okunamadı.');
      if(video.readyState<2)await waitForMediaEvent(video,'loadeddata');
      media.source=video;media.width=video.videoWidth;media.height=video.videoHeight;media.duration=video.duration;media.clipDuration=Math.min(MAX_VIDEO_SECONDS,video.duration);
      videoStart.max=Math.max(0,video.duration-media.clipDuration).toFixed(1);videoStart.value='0';
      videoControls.hidden=false;updateVideoWindow(media);
    }else{
      throw new Error('Desteklenmeyen dosya türü.');
    }
    if(generation!==selectionGeneration)return;
    cropPanel.hidden=false;renderCropPreview();
    if(media.kind==='gif')previewAnimation=requestAnimationFrame(()=>previewGifFrame(media));
    if(media.kind==='video')await seekVideo(media.video,0);
    say(file.name+' seçildi. Kırpma alanını sürükleyerek ve yakınlaştırarak ayarla.');
  }catch(error){
    if(generation===selectionGeneration){clearSelection();chosen=null;say(file.name+' açılamadı: '+error.message)}
    else releaseMedia(media);
  }
}
function gifPalette(){
  const colors=[];
  for(let i=0;i<256;i++){
    colors.push(Math.round(((i>>5)&7)*255/7),Math.round(((i>>2)&7)*255/7),Math.round((i&3)*255/3));
  }
  return colors;
}
function encodeLzw(pixels){
  if(pixels.length!==GIF_WIDTH*GIF_HEIGHT)throw new Error('GIF karesi 240×240 boyutunda olmalı.');
  const clearCode=256,endCode=257,output=[];
  let codeSize=9,nextCode=258,bitBuffer=0,bitCount=0;
  let dictionary=new Map();
  function writeCode(code){
    bitBuffer|=code<<bitCount;bitCount+=codeSize;
    while(bitCount>=8){output.push(bitBuffer&255);bitBuffer>>>=8;bitCount-=8}
  }
  writeCode(clearCode);
  let prefix=pixels[0];
  for(let i=1;i<pixels.length;i++){
    const value=pixels[i],key=(prefix<<8)|value,found=dictionary.get(key);
    if(found!==undefined){prefix=found;continue}
    writeCode(prefix);
    if(nextCode<4096){
      dictionary.set(key,nextCode++);
      if(nextCode>(1<<codeSize)&&codeSize<12)codeSize++;
    }else{
      writeCode(clearCode);dictionary=new Map();nextCode=258;codeSize=9;
    }
    prefix=value;
  }
  writeCode(prefix);
  if(nextCode===(1<<codeSize)&&codeSize<12)codeSize++;
  writeCode(endCode);
  if(bitCount)output.push(bitBuffer&255);
  return output;
}
function validateLzw(bytes,expectedPixels,frameNumber){
  let bitOffset=0,codeSize=9,nextCode=258,oldCode=-1,codeIndex=0,outputOffset=0,ended=false;
  const prefix=new Uint16Array(4096),suffix=new Uint8Array(4096),stack=new Uint8Array(4097);
  function fail(message,offset=outputOffset){
    const row=Math.floor(offset/GIF_WIDTH),col=offset%GIF_WIDTH;
    throw new Error('GIF kare '+frameNumber+', kod '+codeIndex+', bit '+bitOffset+', piksel '+row+','+col+': '+message);
  }
  function readCode(){
    if(bitOffset+codeSize>bytes.length*8)fail('LZW verisi EOI kodundan önce bitti.');
    let code=0;
    for(let i=0;i<codeSize;i++)code|=((bytes[(bitOffset+i)>>3]>>((bitOffset+i)&7))&1)<<i;
    bitOffset+=codeSize;return code;
  }
  function writePixel(value){
    if(outputOffset>=expectedPixels.length)fail('Karede beklenenden fazla piksel var.');
    if(expectedPixels[outputOffset]!==value)fail('LZW çıktısı kaynak kareyle uyuşmuyor.');
    outputOffset++;
  }
  while(bitOffset+codeSize<=bytes.length*8){
    const code=readCode();codeIndex++;
    if(code===256){codeSize=9;nextCode=258;oldCode=-1;continue}
    if(code===257){ended=true;break}
    if(oldCode<0){
      if(code>=256)fail('Clear kodundan sonra literal kod bekleniyordu.');
      writePixel(code);oldCode=code;continue;
    }
    if(code>nextCode)fail('Sözlükte bulunmayan LZW kodu: '+code);
    const special=code===nextCode,currentCode=special?oldCode:code;
    let current=currentCode,stackLength=0;
    while(current>=258){
      if(current>=nextCode||stackLength>=4096)fail('LZW sözlük zinciri geçersiz.');
      stack[stackLength++]=suffix[current];current=prefix[current];
    }
    if(current>=256)fail('LZW literal kodu geçersiz: '+current);
    const first=current;stack[stackLength++]=first;
    for(let i=stackLength-1;i>=0;i--)writePixel(stack[i]);
    if(special)writePixel(first);
    if(nextCode<4096){
      prefix[nextCode]=oldCode;suffix[nextCode]=first;nextCode++;
      if(nextCode>=(1<<codeSize)&&codeSize<12)codeSize++;
    }
    oldCode=code;
  }
  if(!ended)fail('GIF LZW akışında EOI kodu yok.');
  if(outputOffset!==expectedPixels.length)fail('Kare eksik çözüldü: '+outputOffset+'/'+expectedPixels.length+' piksel.',outputOffset);
}
function appendSubBlocks(output,bytes){
  for(let offset=0;offset<bytes.length;offset+=255){
    const length=Math.min(255,bytes.length-offset);
    output.push(length);
    for(let i=0;i<length;i++)output.push(bytes[offset+i]);
  }
  output.push(0);
}
function createGifWriter(){
  const output=[71,73,70,56,57,97,GIF_WIDTH&255,GIF_WIDTH>>8,GIF_HEIGHT&255,GIF_HEIGHT>>8,0xf7,0,0,...gifPalette()];
  let frameCount=0;
  return {
    addFrame(pixels,delayCs){
      const frameNumber=frameCount+1,compressed=encodeLzw(pixels);
      validateLzw(compressed,pixels,frameNumber);
      const delay=Math.max(2,Math.min(65535,Math.round(delayCs)));
      output.push(0x21,0xf9,0x04,0x04,delay&255,delay>>8,0,0);
      output.push(0x2c,0,0,0,0,GIF_WIDTH&255,GIF_WIDTH>>8,GIF_HEIGHT&255,GIF_HEIGHT>>8,0,8);
      appendSubBlocks(output,compressed);
      if(output.length>MAX_GIF_BYTES)throw new Error('Oluşturulan GIF 1,9 MB sınırını aştı.');
      frameCount++;
    },
    finish(){
      if(!frameCount)throw new Error('Dönüştürülebilecek kare bulunamadı.');
      output.push(0x3b);
      return new Blob([Uint8Array.from(output)],{type:'image/gif'});
    }
  };
}
function encodeGif(frames,delayCs,onProgress){
  const writer=createGifWriter();
  for(let i=0;i<frames.length;i++){
    writer.addFrame(frames[i],delayCs);
    if(onProgress)onProgress(i+1,frames.length);
  }
  return writer.finish();
}
function waitForMediaEvent(media,eventName){
  return new Promise((resolve,reject)=>{
    const timeout=setTimeout(()=>finish(new Error('Medya çözümlenirken zaman aşımı oluştu.')),10000);
    function cleanup(){clearTimeout(timeout);media.removeEventListener(eventName,onReady);media.removeEventListener('error',onError)}
    function finish(error){cleanup();if(error)reject(error);else resolve()}
    function onReady(){finish()}
    function onError(){finish(new Error('Tarayıcı bu medya biçimini çözemedi.'))}
    media.addEventListener(eventName,onReady,{once:true});
    media.addEventListener('error',onError,{once:true});
  });
}
async function seekVideo(video,time){
  if(video.readyState>=2&&Math.abs(video.currentTime-time)<0.001)return;
  await new Promise((resolve,reject)=>{
    const timeout=setTimeout(()=>finish(new Error('Video karesine erişilemedi.')),10000);
    function cleanup(){clearTimeout(timeout);video.removeEventListener('seeked',onSeeked);video.removeEventListener('error',onError)}
    function finish(error){cleanup();if(error)reject(error);else resolve()}
    function onSeeked(){finish()}
    function onError(){finish(new Error('Video karesi okunamadı.'))}
    video.addEventListener('seeked',onSeeked,{once:true});
    video.addEventListener('error',onError,{once:true});
    try{video.currentTime=time}catch(error){finish(error)}
  });
}
async function gifToGif(file,onProgress){
  if(typeof ImageDecoder==='undefined')throw new Error('Animasyonlu GIF kırpmak için ImageDecoder destekli güncel Chrome/Edge kullanın.');
  const decoder=new ImageDecoder({data:await file.arrayBuffer(),type:'image/gif'});
  try{
    await decoder.tracks.ready;
    const track=decoder.tracks.selectedTrack,sourceCount=track?track.frameCount:0;
    if(!sourceCount||sourceCount>10000)throw new Error('GIF kare sayısı geçersiz veya çok yüksek.');
    const stride=Math.max(1,Math.ceil(sourceCount/MAX_GIF_FRAMES)),writer=createGifWriter();
    let pendingPixels=null,pendingDelay=0;
    for(let i=0;i<sourceCount;i++){
      const decoded=await decoder.decode({frameIndex:i}),image=decoded.image;
      const frameDelay=Math.max(2,Math.round((image.duration||125000)/10000));
      if(i%stride===0){
        if(pendingPixels)writer.addFrame(pendingPixels,pendingDelay);
        pendingPixels=frameToPixels(image,image.displayWidth,image.displayHeight);
        pendingDelay=frameDelay;
      }else{
        pendingDelay=Math.min(65535,pendingDelay+frameDelay);
      }
      image.close();
      if(onProgress)onProgress(i+1,sourceCount);
    }
    if(pendingPixels)writer.addFrame(pendingPixels,pendingDelay);
    return writer.finish();
  }finally{decoder.close()}
}
async function videoToGif(media,onProgress){
  const video=media.video,frames=[],start=Number(videoStart.value),duration=media.clipDuration;
  const frameCount=Math.max(1,Math.ceil(duration*VIDEO_FPS));
  for(let i=0;i<frameCount;i++){
    const time=Math.min(start+i/VIDEO_FPS,start+duration-0.01);
    await seekVideo(video,time);
    frames.push(frameToPixels(video,video.videoWidth,video.videoHeight));
    if(onProgress)onProgress(i+1,frameCount);
    say(media.file.name+' dönüştürülüyor: '+(i+1)+'/'+frameCount+' kare');
  }
  return encodeGif(frames,Math.max(2,Math.round(100/VIDEO_FPS)));
}
async function convertToGif(file,media,onProgress){
  const ext=fileExtension(file.name);
  let blob;
  if(['jpg','jpeg','png','webp'].includes(ext))blob=encodeGif([frameToPixels(media.source,media.width,media.height)],100,onProgress);
  else if(ext==='gif')blob=await gifToGif(file,onProgress);
  else if(['mp4','webm','mov'].includes(ext))blob=await videoToGif(media,onProgress);
  else throw new Error('Desteklenmeyen dosya türü.');
  return new File([blob],outputGifName(file.name),{type:'image/gif'});
}
async function refresh(){
  try{
    const r=await fetch('/api/files',{cache:'no-store'});if(!r.ok)throw new Error(await r.text());
    const data=await r.json();filesBox.replaceChildren();
    if(!data.files.length){const e=document.createElement('div');e.className='empty';e.textContent='Henüz GIF yüklenmedi.';filesBox.append(e);return}
    for(const f of data.files){
      const row=document.createElement('div');row.className='file';
      const info=document.createElement('div');info.className='file-info';
      const name=document.createElement('div');name.className='file-name';name.textContent=f.name+(f.active?' ✓':'');
      const size=document.createElement('div');size.className='size';size.textContent=formatSize(f.size)+(f.active?' · oynatılıyor/seçili':'');
      info.append(name,size);const actions=document.createElement('div');actions.className='file-actions';
      const select=document.createElement('button');select.textContent=f.active?'Seçili':'Oynat';select.disabled=f.active;select.addEventListener('click',()=>setActive(f.name));
      const del=document.createElement('button');del.className='danger';del.textContent='Sil';del.addEventListener('click',()=>removeFile(f.name));
      actions.append(select,del);row.append(info,actions);filesBox.append(row);
    }
  }catch(e){filesBox.textContent='Dosyalar alınamadı: '+e.message}
}
async function setActive(name){
  try{const r=await fetch('/api/active',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({name})});if(!r.ok)throw new Error(await r.text());say('Oynatma seçimi güncellendi.');await refresh()}
  catch(e){say('Seçim başarısız: '+e.message)}
}
async function refreshMode(){
  try{
    const r=await fetch('/api/mode',{cache:'no-store'});if(!r.ok)throw new Error(await r.text());
    const data=await r.json();displayMode.value=data.mode;faceExpression.value=data.face;updateExpressionTestButton();
  }catch(e){say('Ekran modu alınamadı: '+e.message)}
}
function updateExpressionTestButton(){nextExpressionButton.disabled=faceExpression.value!=='auto'||displayMode.value!=='eyes'}
faceExpression.addEventListener('change',updateExpressionTestButton);
displayMode.addEventListener('change',updateExpressionTestButton);
document.querySelector('#applyMode').addEventListener('click',async()=>{
  try{
    const r=await fetch('/api/mode',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({mode:displayMode.value})});
    if(!r.ok)throw new Error(await r.text());
    updateExpressionTestButton();
    say(displayMode.value==='eyes'?'Bekleme ekranı etkinleştirildi ve kaydedildi.':'GIF oynatma modu etkinleştirildi ve kaydedildi.');
  }catch(e){say('Ekran modu kaydedilemedi: '+e.message)}
});
document.querySelector('#saveFaceExpression').addEventListener('click',async()=>{
  try{
    const r=await fetch('/api/expression',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({face:faceExpression.value})});
    if(!r.ok)throw new Error(await r.text());
    say('Yüz ifadesi kaydedildi ve uygulandı.');
  }catch(e){say('Yüz ifadesi kaydedilemedi: '+e.message)}
});
document.querySelector('#nextExpression').addEventListener('click',async()=>{
  try{
    const r=await fetch('/api/expression',{method:'POST'});if(!r.ok)throw new Error(await r.text());
    say('Sıradaki pozitif ifade gösteriliyor.');
  }catch(e){say('İfade değiştirilemedi: '+e.message)}
});
document.querySelector('#stop').addEventListener('click',async()=>{
  try{const r=await fetch('/api/active',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({name:''})});if(!r.ok)throw new Error(await r.text());say('Oynatma durduruluyor…');await refresh()}
  catch(e){say('Oynatma durdurulamadı: '+e.message)}
});
async function removeFile(name){
  if(!confirm(name+' silinsin mi?'))return;
  try{const r=await fetch('/api/delete',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams({name})});if(!r.ok)throw new Error(await r.text());say('Dosya silindi.');await refresh()}
  catch(e){say('Silme başarısız: '+e.message)}
}
function setFiles(list){
  const files=Array.from(list||[]);
  if(!files.length){chosen=null;clearSelection();say('');return}
  chosen=files[0];
  if(files.length>1)say('Kırpma alanı her dosya için ayrı seçildiğinden ilk dosya açıldı; diğerlerini sırayla seçin.');
  prepareSelection(chosen);
}
picker.addEventListener('change',()=>{setFiles(picker.files);picker.value=''});
cropZoom.addEventListener('input',renderCropPreview);
let cropPointer=null,previewSeekGeneration=0;
cropPreview.addEventListener('pointerdown',event=>{
  if(!selectedMedia)return;
  cropPointer={id:event.pointerId,x:event.clientX,y:event.clientY};
  cropPreview.setPointerCapture(event.pointerId);
});
cropPreview.addEventListener('pointermove',event=>{
  if(!cropPointer||cropPointer.id!==event.pointerId||!selectedMedia)return;
  const rect=cropPreview.getBoundingClientRect();
  cropOffset.x+=(event.clientX-cropPointer.x)*GIF_WIDTH/rect.width;
  cropOffset.y+=(event.clientY-cropPointer.y)*GIF_HEIGHT/rect.height;
  cropPointer.x=event.clientX;cropPointer.y=event.clientY;
  renderCropPreview();
});
for(const event of ['pointerup','pointercancel','lostpointercapture'])cropPreview.addEventListener(event,()=>{cropPointer=null});
videoStart.addEventListener('input',async()=>{
  const media=selectedMedia;
  if(!media||media.kind!=='video')return;
  updateVideoWindow(media);
  const generation=++previewSeekGeneration;
  try{
    await seekVideo(media.video,Number(videoStart.value));
    if(generation===previewSeekGeneration&&selectedMedia===media)renderCropPreview();
  }catch(error){say('Video önizlemesi güncellenemedi: '+error.message)}
});
for(const event of ['dragenter','dragover'])drop.addEventListener(event,e=>{e.preventDefault();drop.classList.add('over')});
for(const event of ['dragleave','drop'])drop.addEventListener(event,e=>{e.preventDefault();drop.classList.remove('over')});
drop.addEventListener('drop',e=>setFiles(e.dataTransfer.files));
uploadButton.addEventListener('click',async()=>{
  if(!chosen||!selectedMedia){say('Önce desteklenen bir dosya seç.');return}
  const file=chosen,media=selectedMedia;
  uploadButton.disabled=true;
  try{
    say(file.name+' hazırlanıyor…');
    const gifFile=await convertToGif(file,media,(frame,total)=>say(file.name+' dönüştürülüyor: '+frame+'/'+total+' kare'));
    say(gifFile.name+' yükleniyor ('+formatSize(gifFile.size)+')…');
    const body=new FormData();body.append('file',gifFile,gifFile.name);
    const r=await fetch('/upload',{method:'POST',body});const text=await r.text();if(!r.ok)throw new Error(text);
    say(gifFile.name+' yüklendi.');chosen=null;clearSelection();await refresh();
  }catch(error){say(file.name+' yüklenemedi: '+error.message);await refresh()}
  finally{uploadButton.disabled=false}
});
refreshMode();refresh();
</script>
</body>
</html>
)HTML";

String jsonEscape(const String& input) {
  String output;
  output.reserve(input.length() + 8);
  for (size_t i = 0; i < input.length(); ++i) {
    const char c = input[i];
    if (c == '"' || c == '\\') {
      output += '\\';
      output += c;
    } else if (static_cast<uint8_t>(c) < 0x20) {
      output += ' ';
    } else {
      output += c;
    }
  }
  return output;
}

bool validGifName(const String& name) {
  if (name.length() == 0 || name.length() > 64 || name[0] == '.' ||
      name.indexOf("..") >= 0 || name.indexOf('/') >= 0 ||
      name.indexOf('\\') >= 0) {
    return false;
  }
  for (size_t i = 0; i < name.length(); ++i) {
    const char c = name[i];
    if (!(isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' ||
          c == '.')) {
      return false;
    }
  }
  String extension = name.substring(name.length() - 4);
  extension.toLowerCase();
  return extension == ".gif";
}

String normalizeLittleFSPath(const String& name) {
  if (name.length() == 0 || name[0] == '/') return name;
  return "/" + name;
}

String gifNameFromPath(const String& path) {
  String name = path;
  while (name.startsWith("/")) name.remove(0, 1);
  return name;
}

String selectedName() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const String name = selectedGif;
  xSemaphoreGive(stateMutex);
  return name;
}

String playingName() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const String name = playingGif;
  xSemaphoreGive(stateMutex);
  return name;
}

bool eyesModeSelected() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool selected = eyesMode;
  xSemaphoreGive(stateMutex);
  return selected;
}

uint8_t faceSettingSelected() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint8_t selected = faceSetting;
  xSemaphoreGive(stateMutex);
  return selected;
}

uint32_t eyeExpressionRequestCount() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint32_t requests = eyeExpressionRequests;
  xSemaphoreGive(stateMutex);
  return requests;
}

uint32_t displayRecoveryRequestCount() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint32_t requests = displayRecoveryRequests;
  xSemaphoreGive(stateMutex);
  return requests;
}

void setPlayingName(const String& name) {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  playingGif = name;
  xSemaphoreGive(stateMutex);
}

void sendError(int status, const String& message) {
  server.send(status, "text/plain; charset=utf-8", message);
}

bool writeActivePath(const String& name) {
  const String path = name.length() ? normalizeLittleFSPath(name) : "";
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  File activeFile = LittleFS.open("/active.txt", FILE_WRITE);
  bool saved = false;
  if (activeFile) {
    saved = activeFile.print(path) == path.length();
    activeFile.close();
  }
  xSemaphoreGive(fsMutex);
  return saved;
}

void setSelectedName(const String& name) {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  selectedGif = name;
  ++displayRecoveryRequests;
  xSemaphoreGive(stateMutex);
}

bool stopPlaybackForFileChanges(String& previousSelection, String& error) {
  previousSelection = selectedName();
  if (!writeActivePath("")) {
    error = "Oynatma secimi durdurulamadi.";
    return false;
  }
  setSelectedName("");

  const uint32_t startedAt = millis();
  while (playingName().length() > 0 && millis() - startedAt < 3000) {
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  if (playingName().length() == 0) return true;

  const bool restored = writeActivePath(previousSelection);
  setSelectedName(previousSelection);
  error = restored
              ? "Oynatma dosyasi kapatilamadi; onceki secim korundu."
              : "Oynatma durdurulamadi ve onceki secim kaydedilemedi.";
  return false;
}

bool restoreActiveSelection(const String& name) {
  if (name.length() > 0) {
    const String path = normalizeLittleFSPath(name);
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    const bool exists = LittleFS.exists(path);
    xSemaphoreGive(fsMutex);
    if (!exists) return false;
  }
  if (!writeActivePath(name)) return false;
  setSelectedName(name);
  return true;
}

bool isMediaFileName(String name) {
  const int dot = name.lastIndexOf('.');
  if (dot < 0) return false;
  String extension = name.substring(dot);
  extension.toLowerCase();
  return extension == ".gif" || extension == ".jpg" ||
         extension == ".jpeg" || extension == ".png" ||
         extension == ".webp" || extension == ".mp4" ||
         extension == ".webm" || extension == ".mov";
}

bool removeOldMediaFiles(const String& keepName, size_t& removedCount) {
  removedCount = 0;
  for (;;) {
    bool foundCandidate = false;
    bool removedThisPass = false;
    bool removedAll = true;
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    File root = LittleFS.open("/");
    if (!root) {
      xSemaphoreGive(fsMutex);
      Serial.println("[UPLOAD] failed to enumerate LittleFS root");
      return false;
    }

    File file = root.openNextFile();
    while (file) {
      String name = String(file.name());
      const int slash = name.lastIndexOf('/');
      if (slash >= 0) name = name.substring(slash + 1);
      const bool removeFile =
          !file.isDirectory() && isMediaFileName(name) && name != keepName;
      file.close();
      if (removeFile) {
        foundCandidate = true;
        const String path = normalizeLittleFSPath(name);
        if (LittleFS.remove(path)) {
          ++removedCount;
          removedThisPass = true;
          Serial.printf("[UPLOAD] removed old media: %s\n", name.c_str());
        } else {
          Serial.printf("[UPLOAD] failed to remove old media: %s\n",
                        name.c_str());
          removedAll = false;
        }
      }
      file = root.openNextFile();
    }
    root.close();
    xSemaphoreGive(fsMutex);
    if (!foundCandidate) return removedAll;
    if (!removedThisPass) return false;
  }
}

bool promoteUploadedFile(bool& backupRemoved, String& error) {
  const String destination = normalizeLittleFSPath(uploadName);
  bool promoted = false;
  bool hadDestination = false;
  xSemaphoreTake(fsMutex, portMAX_DELAY);

  if (LittleFS.exists(UPLOAD_BACKUP_PATH) &&
      !LittleFS.remove(UPLOAD_BACKUP_PATH)) {
    error = "Eski yukleme yedegi temizlenemedi.";
  } else {
    hadDestination = LittleFS.exists(destination);
    if (!hadDestination || LittleFS.rename(destination, UPLOAD_BACKUP_PATH)) {
      promoted = LittleFS.rename(uploadPath, destination);
      if (!promoted && hadDestination) {
        const bool restored =
            LittleFS.rename(UPLOAD_BACKUP_PATH, destination);
        if (!restored) {
          error = "Eski GIF geri yuklenemedi; LittleFS dosya hatasi.";
        }
      }
    } else {
      error = "Mevcut GIF yedeklenemedi.";
    }
  }

  if (promoted) {
    uploadPath = destination;
    uploadCreated = false;
    backupRemoved = !hadDestination ||
                    LittleFS.remove(UPLOAD_BACKUP_PATH);
  }
  xSemaphoreGive(fsMutex);
  if (!promoted && error.length() == 0) {
    error = "Yeni GIF son dosya adina tasinamadi.";
  }
  return promoted;
}

bool activateUploadedFile() {
  String previousSelection;
  String error;
  if (!stopPlaybackForFileChanges(previousSelection, error)) {
    uploadErrorCode = STATUS_INTERNAL_ERROR;
    uploadError = error;
    return false;
  }

  bool backupRemoved = true;
  if (!promoteUploadedFile(backupRemoved, error)) {
    if (!restoreActiveSelection(previousSelection)) {
      Serial.println("[UPLOAD] previous selection could not be restored");
    }
    uploadErrorCode = STATUS_INTERNAL_ERROR;
    uploadError = error;
    return false;
  }
  if (!writeActivePath(uploadName)) {
    if (!restoreActiveSelection(previousSelection)) {
      Serial.println("[UPLOAD] previous selection could not be restored");
    }
    uploadErrorCode = STATUS_INTERNAL_ERROR;
    uploadError = "GIF yuklendi ancak aktif secim kaydedilemedi.";
    return false;
  }
  setSelectedName(uploadName);
  size_t removedCount = 0;
  const bool removedAll = removeOldMediaFiles(uploadName, removedCount);
  Serial.printf("[UPLOAD] cleanup removed=%u keep=%s freeHeap=%u\n",
                static_cast<unsigned>(removedCount), uploadName.c_str(),
                static_cast<unsigned>(ESP.getFreeHeap()));
  if (!removedAll || !backupRemoved) {
    uploadErrorCode = STATUS_INTERNAL_ERROR;
    uploadError = "GIF etkinlestirildi ancak eski dosyalardan bazilari silinemedi.";
    return false;
  }
  return true;
}

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

const char* faceSettingName(uint8_t setting) {
  switch (setting) {
    case FACE_SMILE: return "smile";
    case FACE_CURIOUS: return "curious";
    case FACE_WINK: return "wink";
    case FACE_ANGRY: return "angry";
    default: return "auto";
  }
}

const char* faceExpressionName(uint8_t expression) {
  switch (expression % 4) {
    case 0: return "smile";
    case 1: return "curious";
    case 2: return "wink";
    default: return "angry";
  }
}

bool parseFaceSetting(const String& name, uint8_t& setting) {
  if (name == "auto") setting = FACE_AUTO;
  else if (name == "smile") setting = FACE_SMILE;
  else if (name == "curious") setting = FACE_CURIOUS;
  else if (name == "wink") setting = FACE_WINK;
  else if (name == "angry") setting = FACE_ANGRY;
  else return false;
  return true;
}

void handleGetMode() {
  const bool selected = eyesModeSelected();
  const uint8_t face = faceSettingSelected();
  String response = "{\"mode\":\"";
  response += selected ? "eyes" : "gif";
  response += "\",\"face\":\"";
  response += faceSettingName(face);
  response += "\"}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(STATUS_OK, "application/json; charset=utf-8", response);
}

void handleSetMode() {
  if (!fsReady) {
    sendError(STATUS_UNAVAILABLE, "LittleFS kullanilamiyor.");
    return;
  }
  if (!server.hasArg("mode") ||
      (server.arg("mode") != "gif" && server.arg("mode") != "eyes")) {
    sendError(STATUS_BAD_REQUEST, "Gecersiz ekran modu.");
    return;
  }

  const bool selectEyes = server.arg("mode") == "eyes";
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  File modeFile = LittleFS.open("/mode.txt", FILE_WRITE);
  bool saved = false;
  if (modeFile) {
    const char* mode = selectEyes ? "eyes" : "gif";
    saved = modeFile.print(mode) == strlen(mode);
    modeFile.close();
  }
  xSemaphoreGive(fsMutex);
  if (!saved) {
    sendError(STATUS_INTERNAL_ERROR, "Ekran modu kaydedilemedi.");
    return;
  }

  xSemaphoreTake(stateMutex, portMAX_DELAY);
  eyesMode = selectEyes;
  ++displayRecoveryRequests;
  xSemaphoreGive(stateMutex);
  server.send(STATUS_OK, "text/plain; charset=utf-8", "Ekran modu kaydedildi.");
}

void handleNextExpression() {
  if (server.hasArg("face")) {
    if (!fsReady) {
      sendError(STATUS_UNAVAILABLE, "LittleFS kullanilamiyor.");
      return;
    }
    uint8_t selectedFace = FACE_AUTO;
    if (!parseFaceSetting(server.arg("face"), selectedFace)) {
      sendError(STATUS_BAD_REQUEST, "Gecersiz yuz ifadesi.");
      return;
    }

    const char* settingName = faceSettingName(selectedFace);
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    File faceFile = LittleFS.open("/face.txt", FILE_WRITE);
    bool saved = false;
    if (faceFile) {
      saved = faceFile.print(settingName) == strlen(settingName);
      faceFile.close();
    }
    xSemaphoreGive(fsMutex);
    if (!saved) {
      sendError(STATUS_INTERNAL_ERROR, "Yuz ifadesi kaydedilemedi.");
      return;
    }
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    faceSetting = selectedFace;
    ++eyeExpressionRequests;
    xSemaphoreGive(stateMutex);
    server.send(STATUS_OK, "text/plain; charset=utf-8",
                "Yuz ifadesi kaydedildi.");
    return;
  }

  if (!eyesModeSelected()) {
    sendError(STATUS_CONFLICT, "Once bekleme ekranini etkinlestirin.");
    return;
  }
  if (faceSettingSelected() != FACE_AUTO) {
    sendError(STATUS_CONFLICT,
              "Once Otomatik (Tatli Ifadeler) modunu secin.");
    return;
  }
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  ++eyeExpressionRequests;
  xSemaphoreGive(stateMutex);
  server.send(STATUS_OK, "text/plain; charset=utf-8",
              "Siradaki pozitif ifade istendi.");
}

void handleFiles() {
  if (!fsReady) {
    sendError(STATUS_UNAVAILABLE, "LittleFS kullanilamiyor.");
    return;
  }

  const String active = selectedName();
  String response = "{\"files\":[";
  bool first = true;
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  File root = LittleFS.open("/");
  if (root) {
    File file = root.openNextFile();
    while (file) {
      String name = String(file.name());
      const int slash = name.lastIndexOf('/');
      if (slash >= 0) name = name.substring(slash + 1);
      const bool includeFile = active.length() > 0 ? name == active : first;
      if (validGifName(name) && !file.isDirectory() && includeFile) {
        if (!first) response += ',';
        first = false;
        response += "{\"name\":\"";
        response += jsonEscape(name);
        response += "\",\"size\":";
        response += String(static_cast<unsigned long>(file.size()));
        response += ",\"active\":";
        response += (name == active ? "true" : "false");
        response += '}';
      }
      file.close();
      file = root.openNextFile();
    }
    root.close();
  }
  xSemaphoreGive(fsMutex);
  response += "]}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(STATUS_OK, "application/json; charset=utf-8", response);
}

void handleSetActive() {
  if (!fsReady) {
    sendError(STATUS_UNAVAILABLE, "LittleFS kullanilamiyor.");
    return;
  }
  if (!server.hasArg("name")) {
    sendError(STATUS_BAD_REQUEST, "Gecersiz GIF adi.");
    return;
  }

  const String name = gifNameFromPath(server.arg("name"));
  if (server.arg("name").length() > 0 && !validGifName(name)) {
    sendError(STATUS_BAD_REQUEST, "Gecersiz GIF adi.");
    return;
  }
  if (name.length() == 0) {
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    File activeFile = LittleFS.open("/active.txt", FILE_WRITE);
    const bool saved = static_cast<bool>(activeFile);
    if (saved) activeFile.close();
    xSemaphoreGive(fsMutex);
    if (!saved) {
      sendError(STATUS_INTERNAL_ERROR, "Oynatma durumu kaydedilemedi.");
      return;
    }
    setSelectedName("");
    Serial.println("[PLAY] playback stopped by request");
    server.send(STATUS_OK, "text/plain; charset=utf-8", "Oynatma durduruluyor.");
    return;
  }

  const String path = normalizeLittleFSPath(name);
  bool exists = false;
  bool saved = false;
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  exists = LittleFS.exists(path);
  if (exists) {
    File activeFile = LittleFS.open("/active.txt", FILE_WRITE);
    if (activeFile) {
      saved = activeFile.print(path) == path.length();
      activeFile.close();
    }
  }
  xSemaphoreGive(fsMutex);

  if (!exists) {
    Serial.printf("[PLAY] request rejected: file not found name=%s path=%s\n",
                  name.c_str(), path.c_str());
    sendError(STATUS_NOT_FOUND, "GIF dosyasi bulunamadi.");
    return;
  }
  if (!saved) {
    Serial.printf("[PLAY] request failed: cannot persist path=%s\n",
                  path.c_str());
    sendError(STATUS_INTERNAL_ERROR, "Oynatma secimi kaydedilemedi.");
    return;
  }
  setSelectedName(name);
  Serial.printf("[PLAY] selected name=%s path=%s\n", name.c_str(),
                path.c_str());
  server.send(STATUS_OK, "text/plain; charset=utf-8", "Oynatma secildi.");
}

void handleDelete() {
  if (!fsReady) {
    sendError(STATUS_UNAVAILABLE, "LittleFS kullanilamiyor.");
    return;
  }
  if (!server.hasArg("name")) {
    sendError(STATUS_BAD_REQUEST, "Gecersiz GIF adi.");
    return;
  }

  const String name = gifNameFromPath(server.arg("name"));
  if (!validGifName(name)) {
    sendError(STATUS_BAD_REQUEST, "Gecersiz GIF adi.");
    return;
  }
  const String path = normalizeLittleFSPath(name);
  bool removed = false;
  bool inUse = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  inUse = name == selectedGif || name == playingGif;
  xSemaphoreGive(stateMutex);

  String previousSelection;
  bool stoppedPlayback = false;
  if (inUse) {
    String error;
    if (!stopPlaybackForFileChanges(previousSelection, error)) {
      sendError(STATUS_CONFLICT, error);
      return;
    }
    stoppedPlayback = true;
  }

  xSemaphoreTake(fsMutex, portMAX_DELAY);
  if (LittleFS.exists(path)) {
    removed = LittleFS.remove(path);
  }
  xSemaphoreGive(fsMutex);

  if (!removed) {
    if (stoppedPlayback && !restoreActiveSelection(previousSelection)) {
      Serial.println("[DELETE] failed to restore previous active selection");
    }
    Serial.printf("[DELETE] failed: file not found or remove failed path=%s\n",
                  path.c_str());
    sendError(STATUS_NOT_FOUND, "Dosya bulunamadi veya silinemedi.");
    return;
  }
  if (stoppedPlayback && previousSelection != name &&
      !restoreActiveSelection(previousSelection)) {
    Serial.println("[DELETE] previous active selection could not be restored");
  }
  Serial.printf("[DELETE] removed path=%s\n", path.c_str());
  server.send(STATUS_OK, "text/plain; charset=utf-8", "Dosya silindi.");
}

String safeUploadName(const String& suppliedName) {
  String name = suppliedName;
  const int slash = name.lastIndexOf('/');
  const int backslash = name.lastIndexOf('\\');
  const int separator = slash > backslash ? slash : backslash;
  if (separator >= 0) name = name.substring(separator + 1);
  return name;
}

void handleUploadChunk() {
  HTTPUpload& upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    uploadInProgress = true;
    uploadFailed = false;
    uploadCreated = false;
    uploadError = "";
    uploadBytes = 0;
    uploadPath = "";
    uploadName = safeUploadName(upload.filename);
    Serial.printf("[UPLOAD] START name=%s freeHeap=%u\n", uploadName.c_str(),
                  static_cast<unsigned>(ESP.getFreeHeap()));
  }

  if (!fsReady) {
    uploadFailed = true;
    uploadErrorCode = STATUS_UNAVAILABLE;
    uploadError = "LittleFS kullanilamiyor.";
    return;
  }

  if (upload.status == UPLOAD_FILE_START) {
    if (!validGifName(uploadName)) {
      uploadFailed = true;
      uploadErrorCode = STATUS_BAD_REQUEST;
      uploadError = "Gecerli bir .gif dosya adi gerekli.";
      Serial.printf("[UPLOAD] REJECTED name=%s reason=invalid filename heap=%u\n",
                    uploadName.c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
      return;
    }

    uploadPath = UPLOAD_TEMP_PATH;
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    const bool cleared = !LittleFS.exists(uploadPath) ||
                         LittleFS.remove(uploadPath);
    if (cleared) uploadFile = LittleFS.open(uploadPath, FILE_WRITE);
    xSemaphoreGive(fsMutex);
    if (!cleared) {
      uploadFailed = true;
      uploadErrorCode = STATUS_INTERNAL_ERROR;
      uploadError = "Onceki gecici yukleme dosyasi silinemedi.";
    } else if (!uploadFile) {
      uploadFailed = true;
      uploadErrorCode = STATUS_STORAGE_FULL;
      uploadError = "Dosya LittleFS uzerinde olusturulamadi.";
    } else {
      uploadCreated = true;
      Serial.printf("[UPLOAD] receiving path=%s freeHeap=%u\n",
                    uploadPath.c_str(),
                    static_cast<unsigned>(ESP.getFreeHeap()));
    }
  } else if (upload.status == UPLOAD_FILE_WRITE && !uploadFailed) {
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    const size_t written = uploadFile.write(upload.buf, upload.currentSize);
    xSemaphoreGive(fsMutex);
    uploadBytes += written;
    if (written != upload.currentSize) {
      uploadFailed = true;
      uploadErrorCode = STATUS_STORAGE_FULL;
      uploadError = "LittleFS alani dolu veya yazma hatasi.";
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) {
      xSemaphoreTake(fsMutex, portMAX_DELAY);
      uploadFile.close();
      xSemaphoreGive(fsMutex);
    }
    if (uploadBytes == 0 && !uploadFailed) {
      uploadFailed = true;
      uploadErrorCode = STATUS_BAD_REQUEST;
      uploadError = "Bos dosya yuklenemez.";
    }
    if (!uploadFailed) {
      uint8_t header[10] = {};
      size_t headerBytes = 0;
      xSemaphoreTake(fsMutex, portMAX_DELAY);
      File checkFile = LittleFS.open(uploadPath, FILE_READ);
      if (checkFile) {
        headerBytes = checkFile.read(header, sizeof(header));
        checkFile.close();
      }
      xSemaphoreGive(fsMutex);
      const uint16_t width = static_cast<uint16_t>(header[6]) |
                             (static_cast<uint16_t>(header[7]) << 8);
      const uint16_t height = static_cast<uint16_t>(header[8]) |
                              (static_cast<uint16_t>(header[9]) << 8);
      const bool validHeader =
          headerBytes == sizeof(header) &&
          (memcmp(header, "GIF89a", 6) == 0 ||
           memcmp(header, "GIF87a", 6) == 0) &&
          width == DISPLAY_WIDTH && height == DISPLAY_HEIGHT;
      if (!validHeader) {
        uploadFailed = true;
        uploadErrorCode = STATUS_BAD_REQUEST;
        uploadError = "Dosya gecerli bir 240x240 GIF degil.";
        Serial.printf(
            "[UPLOAD] invalid GIF header path=%s bytes=%u signature=%.6s "
            "size=%ux%u\n",
            uploadPath.c_str(), static_cast<unsigned>(uploadBytes),
            reinterpret_cast<const char*>(header), static_cast<unsigned>(width),
            static_cast<unsigned>(height));
      } else {
        Serial.printf("[UPLOAD] VALIDATED path=%s bytes=%u size=%ux%u heap=%u\n",
                      uploadPath.c_str(), static_cast<unsigned>(uploadBytes),
                      static_cast<unsigned>(width),
                      static_cast<unsigned>(height),
                      static_cast<unsigned>(ESP.getFreeHeap()));
      }
    }
    if (uploadFailed && uploadCreated) {
      xSemaphoreTake(fsMutex, portMAX_DELAY);
      const bool removed = LittleFS.remove(uploadPath);
      xSemaphoreGive(fsMutex);
      uploadCreated = false;
      if (!removed) {
        Serial.printf("[UPLOAD] failed to remove invalid temp file=%s\n",
                      uploadPath.c_str());
      }
    }
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    bool removed = true;
    if (uploadCreated) {
      xSemaphoreTake(fsMutex, portMAX_DELAY);
      uploadFile.close();
      removed = LittleFS.remove(uploadPath);
      xSemaphoreGive(fsMutex);
      uploadCreated = false;
    }
    uploadFailed = true;
    uploadErrorCode = STATUS_BAD_REQUEST;
    uploadError = "Yukleme iptal edildi.";
    uploadInProgress = false;
    Serial.printf("[UPLOAD] ABORTED bytes=%u tempRemoved=%u freeHeap=%u\n",
                  static_cast<unsigned>(uploadBytes), removed ? 1U : 0U,
                  static_cast<unsigned>(ESP.getFreeHeap()));
  }
}

void handleUploadResult() {
  if (!uploadFailed &&
      (!uploadCreated || uploadName.length() == 0 || uploadBytes == 0)) {
    uploadFailed = true;
    uploadErrorCode = STATUS_BAD_REQUEST;
    uploadError = "Tamamlanmis bir GIF yuklemesi bulunamadi.";
  }
  if (!uploadFailed && !activateUploadedFile()) {
    uploadFailed = true;
  }
  if (uploadFailed && uploadCreated) {
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    uploadFile.close();
    const bool removed = LittleFS.remove(uploadPath);
    xSemaphoreGive(fsMutex);
    uploadCreated = false;
    if (!removed) {
      Serial.printf("[UPLOAD] failed to clean temp file=%s\n",
                    uploadPath.c_str());
    }
  }
  if (uploadFailed) {
    Serial.printf("[UPLOAD] FAILED path=%s bytes=%u error=%s freeHeap=%u\n",
                  uploadPath.c_str(), static_cast<unsigned>(uploadBytes),
                  uploadError.c_str(),
                  static_cast<unsigned>(ESP.getFreeHeap()));
    sendError(uploadErrorCode, uploadError);
  } else {
    Serial.printf("[UPLOAD] DONE path=%s bytes=%u freeHeap=%u\n",
                  uploadPath.c_str(), static_cast<unsigned>(uploadBytes),
                  static_cast<unsigned>(ESP.getFreeHeap()));
    server.send(STATUS_CREATED, "text/plain; charset=utf-8", "GIF yuklendi.");
  }
  uploadInProgress = false;
  uploadPath = "";
  uploadName = "";
  uploadError = "";
  uploadBytes = 0;
  uploadFailed = false;
  uploadCreated = false;
}

void handleNotFound() {
  server.sendHeader("Location", "http://192.168.4.1/", true);
  server.send(STATUS_FOUND, "text/plain; charset=utf-8", "Captive Portal");
}

void GIFDraw(GIFDRAW* draw) {
  const int canvasWidth = gif.getCanvasWidth();
  const int canvasHeight = gif.getCanvasHeight();
  const int offsetX = (DISPLAY_WIDTH - canvasWidth) / 2;
  const int offsetY = (DISPLAY_HEIGHT - canvasHeight) / 2;
  const int targetY = offsetY + draw->iY + draw->y;
  gifLastDrawRow = draw->iY + draw->y;
  if (targetY < 0 || targetY >= DISPLAY_HEIGHT) return;

  const uint8_t* indices = draw->pPixels;
  const uint16_t* palette = draw->pPalette;
  int runStart = -1;
  int runLength = 0;
  uint16_t line[DISPLAY_WIDTH];

  for (int i = 0; i < draw->iWidth; ++i) {
    const int targetX = offsetX + draw->iX + i;
    const uint8_t index = indices[i];
    const bool visible = targetX >= 0 && targetX < DISPLAY_WIDTH &&
                         (!draw->ucHasTransparency ||
                          index != draw->ucTransparent);
    if (visible) {
      if (runStart < 0) runStart = targetX;
      line[runLength++] = palette[index];
    } else if (runLength > 0) {
      display.pushImage(runStart, targetY, runLength, 1, line);
      runStart = -1;
      runLength = 0;
    }
  }
  if (runLength > 0) {
    display.pushImage(runStart, targetY, runLength, 1, line);
  }
}

void drawEye(int centerX, int centerY, int radiusX, int radiusY,
             int pupilOffsetX, int pupilOffsetY, int blinkPercent,
             bool redraw) {
  const int halfHeight = max(1, radiusY * blinkPercent / 100);
  if (redraw || blinkPercent < 100) {
    display.fillRect(centerX - radiusX - 2, centerY - radiusY - 2,
                     radiusX * 2 + 5, radiusY * 2 + 5, 0x0000);
  }
  display.fillEllipse(centerX, centerY, radiusX, halfHeight, EYE_COLOR);
  if (halfHeight > 5) {
    const int pupilRadius = min(7, max(3, halfHeight / 3));
    display.fillCircle(centerX + pupilOffsetX,
                       centerY + pupilOffsetY * blinkPercent / 100,
                       pupilRadius, 0x0000);
  }
}

void drawThickLine(int x1, int y1, int x2, int y2, int thickness) {
  const int half = thickness / 2;
  for (int offset = -half; offset <= half; ++offset) {
    display.drawLine(x1, y1 + offset, x2, y2 + offset, EYE_COLOR);
  }
}

void drawSmileMouth() {
  drawThickLine(98, 162, 108, 169, 4);
  drawThickLine(108, 169, 120, 172, 4);
  drawThickLine(120, 172, 132, 169, 4);
  drawThickLine(132, 169, 142, 162, 4);
}

void drawAngryMouth() {
  drawThickLine(98, 163, 109, 172, 4);
  drawThickLine(109, 172, 120, 176, 4);
  drawThickLine(120, 176, 131, 172, 4);
  drawThickLine(131, 172, 142, 163, 4);
}

void drawEyes(uint8_t expression, uint32_t now, uint32_t forcedBlinkAt,
              bool forceBlink, bool redraw) {
  int blinkPercent = 100;
  const uint32_t naturalBlinkPhase = now % 6200;
  if (naturalBlinkPhase < 180) {
    const uint32_t phase = naturalBlinkPhase < 90
                               ? naturalBlinkPhase
                               : 180 - naturalBlinkPhase;
    blinkPercent = max(2, 100 - static_cast<int>(phase * 100 / 90));
  }
  if (forceBlink) {
    const uint32_t elapsed = now - forcedBlinkAt;
    if (elapsed < 180) {
      const uint32_t phase = elapsed < 90 ? elapsed : 180 - elapsed;
      blinkPercent = min(blinkPercent,
                         max(2, 100 - static_cast<int>(phase * 100 / 90)));
    }
  }

  display.startWrite();
  if (redraw) display.fillRect(45, 62, 150, 128, 0x0000);
  switch (expression % 4) {
    case 0:
      drawThickLine(56, 80, 68, 74, 3);
      drawThickLine(68, 74, 81, 73, 3);
      drawThickLine(81, 73, 94, 78, 3);
      drawThickLine(146, 78, 159, 73, 3);
      drawThickLine(159, 73, 172, 74, 3);
      drawThickLine(172, 74, 184, 80, 3);
      drawEye(82, 118, 25, 25, 2, 4, blinkPercent, redraw);
      drawEye(158, 118, 25, 25, 2, 4, blinkPercent, redraw);
      drawSmileMouth();
      break;
    case 1:
      drawThickLine(57, 78, 70, 70, 3);
      drawThickLine(70, 70, 84, 69, 3);
      drawThickLine(146, 73, 160, 69, 3);
      drawThickLine(160, 69, 183, 77, 3);
      drawEye(82, 118, 29, 29, -5, 3, blinkPercent, redraw);
      drawEye(158, 118, 29, 29, 4, 3, blinkPercent, redraw);
      display.fillEllipse(120, 170, 8, 11, EYE_COLOR);
      display.fillEllipse(120, 169, 4, 7, 0x0000);
      break;
    case 2:
      drawThickLine(56, 82, 68, 76, 3);
      drawThickLine(68, 76, 81, 75, 3);
      drawThickLine(146, 76, 159, 73, 3);
      drawThickLine(159, 73, 184, 81, 3);
      drawEye(82, 118, 25, 27, 2, 4, blinkPercent, redraw);
      drawThickLine(145, 119, 158, 124, 3);
      drawThickLine(158, 124, 171, 119, 3);
      drawSmileMouth();
      break;
    default:
      drawThickLine(53, 76, 75, 84, 4);
      drawThickLine(75, 84, 99, 97, 4);
      drawThickLine(141, 97, 165, 84, 4);
      drawThickLine(165, 84, 187, 76, 4);
      drawEye(82, 118, 26, 15, 1, 2, blinkPercent, redraw);
      drawEye(158, 118, 26, 15, -1, 2, blinkPercent, redraw);
      drawAngryMouth();
      break;
  }
  display.endWrite();
}

void recoverDisplay(const char* reason) {
  Serial.printf("[DISPLAY] recovery start reason=%s freeHeap=%u\n", reason,
                static_cast<unsigned>(ESP.getFreeHeap()));
  bool initialized = false;
  for (uint8_t attempt = 1; attempt <= 3 && !initialized; ++attempt) {
    initialized = display.init();
    if (!initialized) {
      Serial.printf("[DISPLAY] reinit failed attempt=%u reason=%s\n",
                    static_cast<unsigned>(attempt), reason);
      vTaskDelay(pdMS_TO_TICKS(50));
    }
  }
  if (!initialized) {
    Serial.printf("[DISPLAY] recovery exhausted reason=%s; rebooting\n",
                  reason);
    Serial.flush();
    ESP.restart();
    return;
  }
  display.setRotation(0);
  display.fillScreen(0x0000);
  Serial.printf("[DISPLAY] recovery complete reason=%s freeHeap=%u\n", reason,
                static_cast<unsigned>(ESP.getFreeHeap()));
}

void* GIFOpenFile(const char* filename, int32_t* size) {
  const String path = normalizeLittleFSPath(String(filename));
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  File* file = new File(LittleFS.open(path, FILE_READ));
  if (!*file) {
    Serial.printf("[GIF] file open failed path=%s exists=%u\n", path.c_str(),
                  LittleFS.exists(path));
    delete file;
    file = nullptr;
  } else {
    *size = static_cast<int32_t>(file->size());
    Serial.printf("[GIF] file opened path=%s size=%ld\n", path.c_str(),
                  static_cast<long>(*size));
  }
  xSemaphoreGive(fsMutex);
  return file;
}

void GIFCloseFile(void* handle) {
  File* file = static_cast<File*>(handle);
  if (file) {
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    file->close();
    xSemaphoreGive(fsMutex);
    delete file;
  }
}

int32_t GIFReadFile(GIFFILE* gifFile, uint8_t* buffer, int32_t length) {
  File* file = static_cast<File*>(gifFile->fHandle);
  if (!file || length <= 0) return 0;
  const int32_t remaining = gifFile->iSize - gifFile->iPos;
  if (remaining <= 0) return 0;
  const size_t requested = static_cast<size_t>(min(length, remaining));
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  gifLastReadStart = static_cast<int32_t>(file->position());
  const size_t bytesRead = file->read(buffer, requested);
  gifFile->iPos = static_cast<int32_t>(file->position());
  gifLastReadEnd = gifFile->iPos;
  xSemaphoreGive(fsMutex);
  return static_cast<int32_t>(bytesRead);
}

int32_t GIFSeekFile(GIFFILE* gifFile, int32_t position) {
  File* file = static_cast<File*>(gifFile->fHandle);
  if (!file || position < 0) return -1;
  xSemaphoreTake(fsMutex, portMAX_DELAY);
  const bool sought = file->seek(static_cast<uint32_t>(position));
  gifFile->iPos = static_cast<int32_t>(file->position());
  gifLastReadStart = gifFile->iPos;
  gifLastReadEnd = gifFile->iPos;
  xSemaphoreGive(fsMutex);
  return sought ? gifFile->iPos : -1;
}

const char* gifErrorName(int error) {
  switch (error) {
    case GIF_SUCCESS: return "success";
    case GIF_DECODE_ERROR: return "decode error";
    case GIF_TOO_WIDE: return "canvas too wide";
    case GIF_INVALID_PARAMETER: return "invalid parameter";
    case GIF_UNSUPPORTED_FEATURE: return "unsupported feature";
    case GIF_FILE_NOT_OPEN: return "file not open";
    case GIF_EARLY_EOF: return "unexpected end of file";
    case GIF_EMPTY_FRAME: return "end of animation";
    case GIF_BAD_FILE: return "invalid GIF";
    case GIF_ERROR_MEMORY: return "out of memory";
    default: return "unknown error";
  }
}

void playbackTask(void*) {
  gif.begin(BIG_ENDIAN_PIXELS);
  playbackHeartbeatMs = millis();
  String currentName;
  bool opened = false;
  uint32_t framesInCycle = 0;
  bool drawingEyes = false;
  bool faceNeedsRedraw = true;
  uint8_t expression = 0;
  uint8_t activeFaceSetting = FACE_AUTO;
  uint32_t lastExpressionChange = millis();
  uint32_t lastExpressionRequest = eyeExpressionRequestCount();
  uint32_t lastDisplayRecoveryRequest = displayRecoveryRequestCount();
  uint32_t forcedBlinkAt = 0;
  bool forceBlink = false;
  bool uploadPauseLogged = false;

  for (;;) {
    const uint32_t now = millis();
    playbackHeartbeatMs = now;
    if (uploadInProgress) {
      if (!uploadPauseLogged) {
        Serial.printf("[DISPLAY] paused for upload mode=%s freeHeap=%u\n",
                      eyesModeSelected() ? "face" : "gif",
                      static_cast<unsigned>(ESP.getFreeHeap()));
        uploadPauseLogged = true;
      }
      if (opened) {
        gif.close();
        opened = false;
      }
      currentName = "";
      setPlayingName("");
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    if (uploadPauseLogged) {
      Serial.printf("[DISPLAY] resumed after upload mode=%s freeHeap=%u\n",
                    eyesModeSelected() ? "face" : "gif",
                    static_cast<unsigned>(ESP.getFreeHeap()));
      uploadPauseLogged = false;
    }

    const uint32_t recoveryRequest = displayRecoveryRequestCount();
    if (recoveryRequest != lastDisplayRecoveryRequest) {
      lastDisplayRecoveryRequest = recoveryRequest;
      if (opened) {
        gif.close();
        opened = false;
      }
      currentName = "";
      setPlayingName("");
      drawingEyes = false;
      recoverDisplay("mode-or-selection-change");
    }

    if (eyesModeSelected()) {
      if (opened) {
        gif.close();
        opened = false;
      }
      if (!drawingEyes) {
        setPlayingName("");
        currentName = "";
        display.fillScreen(0x0000);
        drawingEyes = true;
        faceNeedsRedraw = true;
        activeFaceSetting = faceSettingSelected();
        if (activeFaceSetting == FACE_AUTO) {
          if (expression >= 3) expression = 0;
        } else {
          expression = activeFaceSetting - FACE_SMILE;
        }
        lastExpressionChange = now;
        lastExpressionRequest = eyeExpressionRequestCount();
        Serial.printf("[DISPLAY] face loop running setting=%s expression=%s heap=%u\n",
                      faceSettingName(activeFaceSetting),
                      faceExpressionName(expression),
                      static_cast<unsigned>(ESP.getFreeHeap()));
      }
      const uint32_t requestCount = eyeExpressionRequestCount();
      const uint8_t requestedFaceSetting = faceSettingSelected();
      if (requestCount != lastExpressionRequest ||
          requestedFaceSetting != activeFaceSetting) {
        lastExpressionRequest = requestCount;
        activeFaceSetting = requestedFaceSetting;
        expression = activeFaceSetting == FACE_AUTO
                         ? (expression + 1) % 3
                         : activeFaceSetting - FACE_SMILE;
        lastExpressionChange = now;
        forceBlink = true;
        forcedBlinkAt = now;
        faceNeedsRedraw = true;
        Serial.printf("[DISPLAY] face expression=%s setting=%s heap=%u\n",
                      faceExpressionName(expression),
                      faceSettingName(activeFaceSetting),
                      static_cast<unsigned>(ESP.getFreeHeap()));
      }
      if (activeFaceSetting == FACE_AUTO &&
          now - lastExpressionChange >= EXPRESSION_INTERVAL_MS) {
        expression = (expression + 1) % 3;
        lastExpressionChange = now;
        forceBlink = true;
        forcedBlinkAt = now;
        faceNeedsRedraw = true;
        Serial.printf("[DISPLAY] face expression=%s setting=auto heap=%u\n",
                      faceExpressionName(expression),
                      static_cast<unsigned>(ESP.getFreeHeap()));
      }
      if (forceBlink && now - forcedBlinkAt >= 180) forceBlink = false;
      drawEyes(expression, now, forcedBlinkAt, forceBlink, faceNeedsRedraw);
      faceNeedsRedraw = false;
      vTaskDelay(pdMS_TO_TICKS(40));
      continue;
    }
    if (drawingEyes) {
      display.fillScreen(0x0000);
      drawingEyes = false;
      Serial.printf("[DISPLAY] face loop stopped; GIF playback freeHeap=%u\n",
                    static_cast<unsigned>(ESP.getFreeHeap()));
    }

    const String requestedName = fsReady ? selectedName() : "";
    if (requestedName != currentName) {
      if (opened) {
        gif.close();
        opened = false;
      }
      setPlayingName("");
      currentName = requestedName;
      framesInCycle = 0;
      if (currentName.length()) {
        const String path = normalizeLittleFSPath(currentName);
        Serial.printf("[GIF] opening selected name=%s path=%s heap=%u\n",
                      currentName.c_str(), path.c_str(),
                      static_cast<unsigned>(ESP.getFreeHeap()));
        display.fillScreen(0x0000);
        setPlayingName(currentName);
        opened = gif.open(path.c_str(), GIFOpenFile, GIFCloseFile,
                          GIFReadFile, GIFSeekFile, GIFDraw);
        if (!opened) {
          const int error = gif.getLastError();
          Serial.printf("[GIF] open failed path=%s error=%d (%s)\n",
                        path.c_str(), error, gifErrorName(error));
          gif.close();
          setPlayingName("");
          currentName = "";
          recoverDisplay("gif-open-failure");
          vTaskDelay(pdMS_TO_TICKS(500));
        } else {
          GIFINFO info = {};
          const int infoRead = gif.getInfo(&info);
          if (infoRead) {
            Serial.printf(
                "[GIF] ready path=%s canvas=%dx%d frames=%ld duration=%ldms\n",
                path.c_str(), gif.getCanvasWidth(), gif.getCanvasHeight(),
                static_cast<long>(info.iFrameCount),
                static_cast<long>(info.iDuration));
          } else {
            const int error = gif.getLastError();
            Serial.printf("[GIF] info scan failed path=%s error=%d (%s)\n",
                          path.c_str(), error, gifErrorName(error));
          }
          gif.reset();
        }
      } else {
        display.fillScreen(0x0000);
      }
    }

    if (opened) {
      gifLastDrawRow = -1;
      gifLastReadStart = -1;
      gifLastReadEnd = -1;
      const uint32_t frameNumber = framesInCycle + 1;
      const int frameResult = gif.playFrame(true, nullptr);
      const int error = gif.getLastError();
      if (frameResult < 0 ||
          (error != GIF_SUCCESS && error != GIF_EMPTY_FRAME)) {
        Serial.printf(
            "[GIF] playback failed name=%s frame=%lu row=%ld result=%d "
            "errorCode=%d (%s) fileBytes=%ld..%ld; AnimatedGIF does not expose "
            "the LZW code index\n",
            currentName.c_str(), static_cast<unsigned long>(frameNumber),
            static_cast<long>(gifLastDrawRow), frameResult, error,
            gifErrorName(error), static_cast<long>(gifLastReadStart),
            static_cast<long>(gifLastReadEnd));
        gif.close();
        opened = false;
        setPlayingName("");
        currentName = "";
        recoverDisplay("gif-playback-error");
        vTaskDelay(pdMS_TO_TICKS(500));
      } else {
        if (error == GIF_SUCCESS) ++framesInCycle;
        if (frameResult == 0) {
          Serial.printf("[GIF] cycle complete name=%s decodedFrames=%lu heap=%u\n",
                        currentName.c_str(),
                        static_cast<unsigned long>(framesInCycle),
                        static_cast<unsigned>(ESP.getFreeHeap()));
          framesInCycle = 0;
          gif.reset();
          vTaskDelay(pdMS_TO_TICKS(10));
        }
      }
    } else {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
}

void networkTask(void*) {
  dnsServer.start(53, "*", AP_IP);
  server.begin();
  for (;;) {
    dnsServer.processNextRequest();
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(2));
  }
}

void configureRoutes() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/mode", HTTP_GET, handleGetMode);
  server.on("/api/mode", HTTP_POST, handleSetMode);
  server.on("/api/expression", HTTP_POST, handleNextExpression);
  server.on("/api/files", HTTP_GET, handleFiles);
  server.on("/api/active", HTTP_POST, handleSetActive);
  server.on("/api/delete", HTTP_POST, handleDelete);
  server.on("/upload", HTTP_POST, handleUploadResult, handleUploadChunk);
  server.on("/generate_204", HTTP_GET, handleRoot);
  server.on("/hotspot-detect.html", HTTP_GET, handleRoot);
  server.on("/connecttest.txt", HTTP_GET, handleRoot);
  server.on("/ncsi.txt", HTTP_GET, handleRoot);
  server.on("/fwlink", HTTP_GET, handleRoot);
  server.onNotFound(handleNotFound);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  stateMutex = xSemaphoreCreateMutex();
  fsMutex = xSemaphoreCreateMutex();
  if (!stateMutex || !fsMutex) {
    Serial.println("Mutex olusturulamadi.");
    return;
  }

  display.init();
  display.setRotation(0);
  display.fillScreen(0x0000);

  fsReady = LittleFS.begin(true, "/littlefs", 10, "storage");
  if (fsReady) {
    xSemaphoreTake(fsMutex, portMAX_DELAY);
    File modeFile = LittleFS.open("/mode.txt", FILE_READ);
    if (modeFile) {
      String storedMode = modeFile.readString();
      storedMode.trim();
      if (storedMode == "eyes") {
        eyesMode = true;
      } else if (storedMode != "gif" && storedMode.length() > 0) {
        Serial.printf("[MODE] saved mode invalid: %s\n", storedMode.c_str());
      }
      modeFile.close();
    }
    File faceFile = LittleFS.open("/face.txt", FILE_READ);
    if (faceFile) {
      String storedFace = faceFile.readString();
      storedFace.trim();
      uint8_t restoredFace = FACE_AUTO;
      if (parseFaceSetting(storedFace, restoredFace)) {
        faceSetting = restoredFace;
      } else if (storedFace.length() > 0) {
        Serial.printf("[FACE] saved expression invalid: %s\n",
                      storedFace.c_str());
      }
      faceFile.close();
    }
    File activeFile = LittleFS.open("/active.txt", FILE_READ);
    if (activeFile) {
      String storedPath = activeFile.readString();
      storedPath.trim();
      const String name = gifNameFromPath(storedPath);
      const String path = normalizeLittleFSPath(name);
      if (validGifName(name) && LittleFS.exists(path)) {
        selectedGif = name;
        Serial.printf("[PLAY] restored selection name=%s path=%s\n",
                      name.c_str(), path.c_str());
      } else if (storedPath.length() > 0) {
        Serial.printf("[PLAY] saved selection missing or invalid path=%s\n",
                      storedPath.c_str());
      }
      activeFile.close();
    }
    xSemaphoreGive(fsMutex);
  } else {
    Serial.println("LittleFS baglanamadi; dosya API'si devre disi.");
  }

  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(AP_IP, AP_IP, IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(AP_SSID)) {
    Serial.println("Wi-Fi erisim noktasi baslatilamadi.");
  }
  Serial.print("AP adresi: ");
  Serial.println(WiFi.softAPIP());

  configureRoutes();
  const BaseType_t networkStarted =
      xTaskCreatePinnedToCore(networkTask, "web-server", 8192, nullptr, 1,
                              nullptr, 0);
  const BaseType_t playbackStarted =
      xTaskCreatePinnedToCore(playbackTask, "gif-player", 8192, nullptr, 1,
                              nullptr, 0);
  if (networkStarted != pdPASS) Serial.println("Web sunucusu gorevi baslatilamadi.");
  if (playbackStarted != pdPASS) {
    Serial.println("GIF oynatici gorevi baslatilamadi.");
  } else {
    playbackTaskStarted = true;
  }
}

void loop() {
  if (playbackTaskStarted) {
    const uint32_t now = millis();
    const uint32_t heartbeat = playbackHeartbeatMs;
    if (now - heartbeat > PLAYBACK_STALL_TIMEOUT_MS) {
      Serial.printf("[WATCHDOG] playback stalled heartbeat=%lu now=%lu; rebooting\n",
                    static_cast<unsigned long>(heartbeat),
                    static_cast<unsigned long>(now));
      Serial.flush();
      ESP.restart();
    }
  }
  vTaskDelay(pdMS_TO_TICKS(1000));
}
