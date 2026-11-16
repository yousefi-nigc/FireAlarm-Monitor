# فریمور برد FAM-GW — نسخه 0.1

## ساختار

```
firmware/
├── cubemx/                      پروژه تولیدشده با STM32CubeMX 6.18 (پکیج FW_F4 V1.28.3)
│   ├── FAM-GW.ioc               تنظیمات پایه‌ها، کلاک و پریفرال‌ها
│   ├── Core/                    کد CubeMX — main.c و stm32f4xx_it.c در بخش‌های USER CODE ویرایش شده‌اند
│   ├── Drivers/                 HAL و CMSIS
│   └── Projects/MDK-ARM/        پروژه Keil: FAM-GW.uvprojx
├── app/                         لایه کاربردی — مستقل از HAL، قابل تست
│   ├── app_config.h             ثابت‌ها: زمان‌ها، کلیدهای پیام، پیش‌فرض‌های شبکه
│   ├── board_io.h               رابط سخت‌افزار (ورودی، LED، Watchdog، زمان، MAC)
│   ├── net_if.h                 رابط شبکه (اتصال، ارسال)
│   ├── inputs.c/.h              Debounce ورودی‌ها (200ms)
│   ├── event_queue.c/.h         صف ذخیره و ارسال رویدادها هنگام قطع شبکه
│   ├── telemetry.c/.h           ساخت پیام‌های JSON طبق docs/04-message-format.md
│   └── app.c/.h                 منطق اصلی: رویداد فوری، Heartbeat هر 30 ثانیه، LED ها
├── port/                        پیاده‌سازی روی برد واقعی
│   ├── board_io_stm32.c         با HAL و نام‌های تولیدشده CubeMX
│   └── net_w5500_mqtt.c         W5500 + کتابخانه WIZnet (DHCP، MQTT) + SNTP
├── lib/ioLibrary_Driver/        کتابخانه رسمی WIZnet (MIT) — نسخه e179197، 2026-10-08
└── test/
    ├── test_app.c               42 تست واحد با برد و شبکه جعلی
    └── sim/                     فایل‌های اجرای تست در شبیه‌ساز Keil
```

## وضعیت

| بخش | وضعیت |
|---|---|
| تست واحد `app/` | **42 از 42** در شبیه‌ساز Cortex-M4 در Keil قبول شد |
| کل فریمور | با Arm Compiler 6.23 (Keil MDK 5.42) **بدون خطا** ساخته شد — Code = 41KB از 1MB فلش. 20 هشدار فقط در HAL شرکت ST و کتابخانه WIZnet است، نه کد پروژه. |
| روی برد واقعی | **هنوز اجرا نشده** — برد ساخته نشده است |

## ساخت پروژه

`firmware/cubemx/Projects/MDK-ARM/FAM-GW.uvprojx` را در Keil باز کنید و Build بزنید.
پک STM32F4 در Keil لازم نیست (فایل‌های لازم در Drivers هست)، ولی برای دیباگ و پروگرام با
ST-Link نصب `Keil::STM32F4xx_DFP` از Pack Installer توصیه می‌شود.

تغییرهایی که روی پروژه تولیدشده انجام شده:

1. **کامپایلر:** CubeMX پروژه را برای Arm Compiler 5 ساخت که نصب نیست؛ در `FAM-GW.uvprojx`
   روی **Arm Compiler 6** گذاشته شد.
2. **گروه‌های App، Port و ioLibrary** با مسیرهای Include و تعریف `_WIZCHIP_=5500` اضافه شدند
   (کتابخانه WIZnet به‌طور پیش‌فرض روی W6300 است). فایل `MQTTFormat.c` عمداً اضافه نشده.
3. **main.c:** فراخوانی `app_init()` و `app_poll()` در بخش‌های USER CODE.
4. **stm32f4xx_it.c:** فراخوانی `bio_tick_1ms()` و `net_tick_1ms()` در SysTick_Handler.

> اگر دوباره در CubeMX دکمه Generate Code را زدید، بعد از آن بررسی کنید که کامپایلر هنوز
> Arm Compiler 6 باشد و گروه‌های App، Port و ioLibrary سر جایشان باشند.

## کار باقی‌مانده در CubeMX (با رابط گرافیکی)

**کلاک RTC:** در تولید کد خودکار، CubeMX کلاک RTC را روی **LSI** (نوسان‌ساز داخلی، کم‌دقت)
گذاشت، در حالی که برد کریستال 32.768kHz دارد. برای اصلاح:

1. `FAM-GW.ioc` را در CubeMX باز کنید.
2. در برگه **Clock Configuration**، در بخش RTC Clock Mux گزینه **LSE** را انتخاب کنید.
3. Generate Code بزنید و نکته بالا را بررسی کنید.

تا آن موقع سیستم کار می‌کند، چون ساعت هر 6 ساعت از سرور زمان شبکه (SNTP) اصلاح می‌شود.

## تنظیم پیش از اولین اجرا

در `app/app_config.h` (تا صفحه وب تنظیمات ساخته شود):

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
