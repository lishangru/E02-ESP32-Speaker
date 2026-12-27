#include "esp_rom_sys.h"
#include "fm_radio.h"
#include "fm_filter.h"
#include "board_i2c.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>

static const char *TAG = "fm_radio";
static i2c_master_dev_handle_t s_tuner;
static bool s_patched;

extern const uint8_t patch_start[] asm("_binary_tef_v205_p512_patch_bin_start");
extern const uint8_t patch_end[] asm("_binary_tef_v205_p512_patch_bin_end");
extern const uint8_t lut_start[] asm("_binary_tef_v205_p512_lut_bin_start");
extern const uint8_t lut_end[] asm("_binary_tef_v205_p512_lut_bin_end");

static esp_err_t tuner_write(const uint8_t *bytes, size_t length)
{
    esp_err_t result = i2c_master_transmit(s_tuner, bytes, length, 40);
    esp_rom_delay_us(350);
    return result;
}

static esp_err_t tuner_read(uint8_t command, uint8_t *response, size_t length)
{
    const uint8_t request[] = {0x40, command, 1};
    ESP_RETURN_ON_ERROR(tuner_write(request, sizeof(request)), TAG, "APPL read command 0x%02x", command);
    return i2c_master_receive(s_tuner, response, length, 40);
}

static esp_err_t tuner_status(uint8_t *status)
{
    uint8_t response[2];
    ESP_RETURN_ON_ERROR(tuner_read(0x80, response, sizeof(response)), TAG, "Read operation status");
    if (response[0] || response[1] > 4) return ESP_ERR_INVALID_RESPONSE;
    *status = response[1];
    return ESP_OK;
}

static esp_err_t tuner_upload(uint8_t bank, const uint8_t *data, size_t length)
{
    const uint8_t select_bank[] = {0x1c, 0, bank};
    const uint8_t close_bank[] = {0x1c, 0, 0};
    ESP_RETURN_ON_ERROR(tuner_write(select_bank, sizeof(select_bank)), TAG, "Open boot bank 0x%02x", bank);
    uint8_t frame[25] = {0x1b};
    esp_err_t result = ESP_OK;
    for (size_t offset = 0; offset < length; offset += sizeof(frame) - 1) {
        size_t count = length - offset;
        if (count > sizeof(frame) - 1) count = sizeof(frame) - 1;
        memcpy(frame + 1, data + offset, count);
        result = tuner_write(frame, count + 1);
        if (result != ESP_OK) {
            ESP_LOGE(TAG, "Boot bank 0x%02x failed at byte %u", bank, (unsigned)offset);
            break;
        }
    }
    esp_err_t close_result = tuner_write(close_bank, sizeof(close_bank));
    return result == ESP_OK ? close_result : result;
}

static esp_err_t tuner_activate(void)
{
    uint8_t status;
    if (s_patched && tuner_status(&status) == ESP_OK && status >= 2) return ESP_OK;

    s_patched = false;
    const uint8_t reset[] = {0x1e, 0x5a, 1, 0x5a, 0x5a};
    const uint8_t close_bank[] = {0x1c, 0, 0};
    const uint8_t start[] = {0x14, 0, 1};
    /* Only use the tuner's addressed I²C device on the shared bus. */
    ESP_RETURN_ON_ERROR(tuner_write(reset, sizeof(reset)), TAG, "Reset tuner");
    vTaskDelay(pdMS_TO_TICKS(100) + 1);
    ESP_RETURN_ON_ERROR(tuner_write(close_bank, sizeof(close_bank)), TAG, "Clear boot bank");
    vTaskDelay(pdMS_TO_TICKS(100) + 1);
    ESP_RETURN_ON_ERROR(tuner_upload(0x74, patch_start, (uintptr_t)patch_end - (uintptr_t)patch_start),
                        TAG, "Load V205 p5.12 patch");
    vTaskDelay(pdMS_TO_TICKS(100) + 1);
    ESP_RETURN_ON_ERROR(tuner_upload(0x75, lut_start, (uintptr_t)lut_end - (uintptr_t)lut_start),
                        TAG, "Load V205 p5.12 LUT");
    vTaskDelay(pdMS_TO_TICKS(50) + 1);
    ESP_RETURN_ON_ERROR(tuner_write(start, sizeof(start)), TAG, "Start tuner");
    vTaskDelay(pdMS_TO_TICKS(55) + 1);
    ESP_RETURN_ON_ERROR(tuner_status(&status), TAG, "Verify idle state");
    if (status != 1) return ESP_ERR_INVALID_STATE;

    const uint8_t reference[] = {0x40, 0x04, 1, 0x00, 0xb7, 0x1b, 0x00, 0x00, 0x00};
    const uint8_t activate[] = {0x40, 0x05, 1, 0, 1};
    const uint8_t radio_on[] = {0x40, 0x01, 1, 0, 1};
    ESP_RETURN_ON_ERROR(tuner_write(reference, sizeof(reference)), TAG, "Set 12 MHz reference");
    ESP_RETURN_ON_ERROR(tuner_write(activate, sizeof(activate)), TAG, "Activate tuner");
    vTaskDelay(pdMS_TO_TICKS(110) + 1);
    ESP_RETURN_ON_ERROR(tuner_status(&status), TAG, "Verify active state");
    if (status < 2) return ESP_ERR_INVALID_STATE;

    uint8_t id[6];
    ESP_RETURN_ON_ERROR(tuner_read(0x82, id, sizeof(id)), TAG, "Identify tuner");
    ESP_LOGI(TAG, "Tuner ID %02x%02x, hardware %02x.%02x, firmware %02x.%02x",
             id[0], id[1], id[2], id[3], id[4], id[5]);
    if (id[0] != 9 || id[1] != 14 || id[2] != 2 || id[4] != 5) return ESP_ERR_NOT_SUPPORTED;
    ESP_RETURN_ON_ERROR(tuner_write(radio_on, sizeof(radio_on)), TAG, "Enable radio");
    s_patched = true;
    return ESP_OK;
}

esp_err_t fm_radio_tune(uint16_t frequency)
{
    if (frequency < 8750 || frequency > 10800) return ESP_ERR_INVALID_ARG;
    ESP_RETURN_ON_ERROR(tuner_activate(), TAG, "Tuner startup");
    /* IIS_SD_1 output, Philips 32-bit, clock slave, 48 kHz. */
    const uint8_t digital_audio[] = {0x30, 0x16, 1, 0, 33, 0, 2, 0, 32, 0, 0, 0x12, 0xc0};
    const uint8_t deemphasis[] = {0x20, 0x1f, 1, 0x01, 0xf4}; /* 50 µs */
    const uint8_t tune[] = {0x20, 1, 1, 0, 1, frequency >> 8, frequency & 0xff};
    const uint8_t unmute[] = {0x30, 0x0b, 1, 0, 0};
    ESP_RETURN_ON_ERROR(tuner_write(digital_audio, sizeof(digital_audio)), TAG, "Enable I2S output");
    ESP_RETURN_ON_ERROR(tuner_write(deemphasis, sizeof(deemphasis)), TAG, "Set 50 us FM deemphasis");
    ESP_RETURN_ON_ERROR(tuner_write(tune, sizeof(tune)), TAG, "Tune frequency");
    vTaskDelay(pdMS_TO_TICKS(55) + 1);
    uint8_t status;
    ESP_RETURN_ON_ERROR(tuner_status(&status), TAG, "Verify FM state");
    if (status != 3) return ESP_ERR_INVALID_STATE;
    return tuner_write(unmute, sizeof(unmute));
}
#include "audio_output.h"
#include "fm_audio.h"
#include "speaker_config.h"
#include "freertos/queue.h"
#include "nvs.h"
static QueueHandle_t jobs;
static portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
static fm_radio_status_t state={.frequency=937};
static uint16_t station=937;
static bool active;
typedef struct {char cmd;uint16_t f;} job_t;
void fm_radio_get_status(fm_radio_status_t *out){
 taskENTER_CRITICAL(&mux);*out=state;taskEXIT_CRITICAL(&mux);
}
static esp_err_t quality(int *level,int *noise,int *offset){
 uint8_t q[]={32,129,1},b[14];
 esp_err_t e=tuner_write(q,3);
 if(!e)e=i2c_master_receive(s_tuner,b,14,50);
 if(e)return e;
 *level=(int16_t)(256*b[2]+b[3]);*noise=256*b[4]+b[5];*offset=(int16_t)(256*b[8]+b[9]);
 return ESP_OK;
}
static esp_err_t change(job_t j){
 const bool entering=!active;
 if(active && j.cmd=='F')return ESP_OK;
 if(active){
  audio_output_set_external_playing(false);
  ESP_RETURN_ON_ERROR(fm_audio_set_enabled(false),TAG,"stop RX");
  active=false;
 }
 if(j.cmd=='T'){
  audio_output_select_source(AUDIO_SOURCE_BLUETOOTH);
  audio_output_play_prompt(SPEAKER_PROMPT_BT_MODE);
  if(s_patched && board_i2c_lock(300)){
   const uint8_t mute[]={48,11,1,0,1};tuner_write(mute,5);board_i2c_unlock();
  }
  return ESP_OK;
 }
 if(!board_i2c_lock(500))return ESP_ERR_TIMEOUT;
 int target=j.f?j.f:station,l=0,n=0,o=0;
 esp_err_t e=ESP_OK;
 const bool scan=j.cmd=='A'||j.cmd=='>'||j.cmd=='<';
 int count=0;
 uint8_t hits[26]={0};
 if(scan){
  int best=-10000;
  for(int i=1;i<=206;i++){
   int f=fm_step(station,i,j.cmd=='<');
   e=fm_radio_tune(f*10);if(e)break;
   e=quality(&l,&n,&o);if(e)break;
   if(fm_candidate(l,n,o)){
    int score=l-n-abs(o)/3;
    hits[(f-875)/8]|=(1u<<((f-875)%8));
    count++;
    if(score>best){target=f;best=score;}
    if(j.cmd!='A')break;
   }
   board_i2c_yield(10);
  }
 }
 if(!e)e=fm_radio_tune(target*10);
 if(!e)e=quality(&l,&n,&o);
 if(scan&&!e){
  taskENTER_CRITICAL(&mux);
  state.preset_count=count;
  if(j.cmd=='A'){
   memcpy(state.scan_bits,hits,sizeof hits);
   state.scan_id++;
  }
  taskEXIT_CRITICAL(&mux);
 }
 board_i2c_unlock();
 if(e){s_patched=false;return e;}
 station=target;
 audio_output_select_source(AUDIO_SOURCE_EXTERNAL_PCM);
 audio_output_set_external_format(48000,2);
 audio_output_set_external_playing(true);
 e=fm_audio_set_enabled(true);
 if(e){audio_output_set_external_playing(false);return e;}
 active=true;
 if(entering)audio_output_play_prompt(SPEAKER_PROMPT_RADIO_MODE);
 taskENTER_CRITICAL(&mux);state.level=l;state.noise=n;taskEXIT_CRITICAL(&mux);
 ESP_LOGI(TAG,"FM %d level=%d noise=%d",station,l,n);
 return ESP_OK;
}
static void worker(void *arg){
 job_t j;
 while(1){
  if(xQueueReceive(jobs,&j,pdMS_TO_TICKS(1500))!=pdTRUE){
   if(active&&board_i2c_lock(50)){
    int l,n,o;
    if(!quality(&l,&n,&o)){taskENTER_CRITICAL(&mux);state.level=l;state.noise=n;taskEXIT_CRITICAL(&mux);}
    board_i2c_unlock();
   }
   continue;
  }
  const uint16_t previous=station;
  esp_err_t e=change(j);
  if(e){ESP_LOGE(TAG,"FM error %s",esp_err_to_name(e));audio_output_select_source(AUDIO_SOURCE_BLUETOOTH);}
  if(!e && station!=previous){
   nvs_handle_t h;
   if(nvs_open("board1",NVS_READWRITE,&h)==ESP_OK){
    nvs_set_u16(h,"station",station);nvs_commit(h);nvs_close(h);
   }
  }
  taskENTER_CRITICAL(&mux);state.valid=active;state.frequency=station;state.busy=false;state.scanning=false;state.last_result=e;taskEXIT_CRITICAL(&mux);
 }
}
static esp_err_t enqueue(char c,uint16_t f){
 if(!jobs)return ESP_ERR_INVALID_STATE;
 taskENTER_CRITICAL(&mux);
 bool busy=state.busy;state.busy=true;if(!busy)state.scanning=(c=='A');
 taskEXIT_CRITICAL(&mux);
 if(busy)return ESP_ERR_TIMEOUT;
 job_t j={c,f};
 if(xQueueSend(jobs,&j,0)==pdTRUE)return ESP_OK;
 taskENTER_CRITICAL(&mux);state.busy=false;state.scanning=false;taskEXIT_CRITICAL(&mux);return ESP_FAIL;
}
esp_err_t fm_radio_command(char c){
 if(!strchr("FTA<>",c))return ESP_ERR_NOT_SUPPORTED;
 return enqueue(c,0);
}
esp_err_t fm_radio_set_frequency(uint16_t f){
 if(f<875||f>1080)return ESP_ERR_INVALID_ARG;
 return enqueue('Q',f);
}
esp_err_t fm_radio_init(void){
 if(!board_i2c_bus())return ESP_ERR_INVALID_STATE;
 i2c_device_config_t cfg={.dev_addr_length=I2C_ADDR_BIT_LEN_7,.device_address=100,.scl_speed_hz=400000};
 ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(board_i2c_bus(),&cfg,&s_tuner),TAG,"add");
 ESP_RETURN_ON_ERROR(fm_audio_init(),TAG,"RX");
 jobs=xQueueCreate(1,sizeof(job_t));if(!jobs)return ESP_ERR_NO_MEM;
 nvs_handle_t h;
 if(nvs_open("board1",NVS_READONLY,&h)==ESP_OK){
  nvs_get_u16(h,"station",&station);nvs_close(h);
 }
 if(station<875||station>1080)station=937;
 state.frequency=station;
 if(xTaskCreate(worker,"tef",4096,NULL,3,NULL)!=pdPASS){vQueueDelete(jobs);jobs=NULL;return ESP_ERR_NO_MEM;}
 return ESP_OK;
}
