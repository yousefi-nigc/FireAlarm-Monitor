# فریمور برد FAM-GW — نسخه 0.1

## ساختار

```
firmware/
├── cubemx/FAM-GW.ioc        پروژه STM32CubeMX (پایه‌ها، کلاک، پریفرال‌ها)
├── app/                     لایه کاربردی — مستقل از HAL، قابل تست
│   ├── app_config.h         ثابت‌ها: زمان‌ها، کلیدهای پیام، پیش‌فرض‌های شبکه
│   ├── board_io.h           رابط سخت‌افزار (ورودی، LED، Watchdog، زمان، MAC)
│   ├── net_if.h             رابط شبکه (اتصال، ارسال)
│   ├── inputs.c/.h          Debounce ورودی‌ها (200ms)
│   ├── event_queue.c/.h     صف ذخیره و ارسال رویدادها هنگام قطع شبکه
│   ├── telemetry.c/.h       ساخت پیام‌های JSON طبق docs/04-message-format.md
│   └── app.c/.h             منطق اصلی: رویداد فوری، Heartbeat هر 30 ثانیه، LED ها
├── port/                    پیاده‌سازی روی برد واقعی
│   ├── board_io_stm32.c     با HAL و نام‌های تولیدشده CubeMX
│   └── net_w5500_mqtt.c     W5500 + کتابخانه WIZnet ioLibrary (DHCP، MQTT) + SNTP
└── test/
    ├── test_app.c           42 تست واحد با برد و شبکه جعلی
    └── sim/                 فایل‌های اجرای تست در شبیه‌ساز Keil
```

## وضعیت آزمون

| بخش | وضعیت |
|---|---|
| `app/` | با Arm Compiler 6 (Keil MDK 5.42) برای Cortex-M4 **بدون خطا و هشدار** کامپایل شد. **42 تست از 42 تست** در شبیه‌ساز Keil قبول شد. |
| `port/` | هنوز کامپایل نشده؛ به فایل‌های تولیدشده CubeMX و کتابخانه ioLibrary نیاز دارد. |

تست‌ها این موارد را پوشش می‌دهند: Debounce و رد کردن نویز کوتاه، سرریز شمارنده زمان،
صف رویداد و حذف قدیمی‌ترین در حالت پر، قالب دقیق JSON، تبدیل ولتاژ 24V، ذخیره رویداد هنگام
قطع شبکه و ارسال به ترتیب پس از اتصال، Heartbeat، برچسب زمانی، و LED خطا.

## اتصال به پروژه CubeMX (بعد از Generate Code)

1. **پک STM32F4 را در Keil نصب کنید:** در Pack Installer، بسته `Keil::STM32F4xx_DFP`
   (الان فقط پک STM32F1 نصب است).
2. **کتابخانه WIZnet:** مخزن [ioLibrary_Driver](https://github.com/Wiznet/ioLibrary_Driver) را
   دانلود کنید و این پوشه‌ها را به پروژه اضافه کنید:
   - `Ethernet/` (فایل‌های `wizchip_conf.c`، `socket.c`، `W5500/w5500.c`)
   - `Internet/DHCP/dhcp.c`
   - `Internet/MQTT/` (همه فایل‌های `MQTTPacket` و `MQTTClient.c` و `mqtt_interface.c`)
   - در `wizchip_conf.h` مقدار `_WIZCHIP_` باید **W5500** باشد.
3. فایل‌های `app/*.c` و `port/*.c` را به پروژه Keil اضافه کنید و مسیرهای `app/` و ioLibrary را به
   Include Path بیفزایید.
4. در `Core/Src/main.c` (داخل بخش‌های USER CODE تا با Generate بعدی پاک نشوند):

```c
/* USER CODE BEGIN Includes */
#include "app.h"
#include "board_io.h"
/* USER CODE END Includes */

/* USER CODE BEGIN 2 */
app_init();
/* USER CODE END 2 */

/* inside while (1) */
/* USER CODE BEGIN 3 */
app_poll();
/* USER CODE END 3 */

/* USER CODE BEGIN 4 */
void HAL_SYSTICK_Callback(void)
{
    bio_tick_1ms();
    net_tick_1ms();
}
/* USER CODE END 4 */
```

> اگر Timebase روی TIM6 است، `HAL_SYSTICK_Callback` به‌طور پیش‌فرض صدا زده نمی‌شود. در آن صورت این
> دو تابع را در `HAL_TIM_PeriodElapsedCallback` برای TIM6 صدا بزنید.

5. پیش از اولین اجرا، در `app/app_config.h` این مقادیر را تنظیم کنید (تا صفحه وب تنظیمات ساخته شود):
   - `APP_DEFAULT_SERVER_IP`: آدرس IP کامپیوتری که ThingsBoard روی آن اجرا می‌شود
   - `APP_DEFAULT_TOKEN`: Access Token دستگاه در ThingsBoard
   - `APP_DEFAULT_CLIENT_ID`: کد ساختمان، مثلاً `TEH-001`
   - `APP_DEFAULT_NTP_IP`: سرور زمان شبکه

## نکته Watchdog

Watchdog خارجی TPS3823 حدود 1.6 ثانیه صبر می‌کند، ولی بعضی فراخوانی‌های شبکه (مثل اتصال TCP)
ممکن است بیشتر طول بکشند. برای همین `bio_tick_1ms()` هر دو Watchdog را از وقفه 1ms تازه می‌کند،
**فقط به شرطی** که حلقه اصلی در 5 ثانیه گذشته با `bio_watchdog_kick()` اعلام زنده بودن کرده باشد.
اگر حلقه اصلی گیر کند، برد ریست می‌شود.

## اجرای تست‌ها در شبیه‌ساز Keil

پروژه نمونه `arm_dotproduct_example` از پک CMSIS-DSP (هدف ARMCM4_FP) را کپی کنید و:
فایل‌های `test/test_app.c`، همه `app/*.c` و `test/sim/retarget.c` را جایگزین فایل منبع کنید،
MicroLIB را فعال کنید، Stack را در فایل Scatter به 0x2000 برسانید، در Debug حالت **Simulator** و
فایل `test/sim/run_tests.ini` را انتخاب کنید و Debug را اجرا کنید. نتیجه در `results.txt` ثبت می‌شود.

## کارهای بعدی

- ذخیره رویدادها و تنظیمات در فلش W25Q64 (پایدار در برابر قطع برق)
- صفحه وب تنظیمات داخل برد (IP، آدرس سرور، Token، کد ساختمان)
- به‌روزرسانی فریمور از راه دور (OTA) با Bootloader
- TLS برای ارتباط MQTT در فاز نهایی
