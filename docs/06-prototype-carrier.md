# برد واسط نمونه اولیه (FAM-PROTO)

> **پروژه آماده KiCad:** [`hardware/proto/kicad/`](../hardware/proto/kicad/README.md) — شماتیک کامل، بررسی‌شده با ERC و
> مقایسه Netlist؛ فقط PCB را بچینید. بخش «ساختار پروژه Altium» پایین‌تر برای کسی است که بخواهد در Altium رسم کند.

| مورد | مقدار |
|---|---|
| هدف | امتحان مدارهای واقعی برد نهایی روی یک PCB دولایه ارزان، پیش از ساخت برد چهارلایه |
| میکرو | روی برد آماده **STM32F4DISCOVERY** (همان STM32F407VGT6) — با سیم جامپر وصل می‌شود |
| شبکه | ماژول آماده W5500 روی سوکت |
| PCB | دولایه، حدود 100 × 100 میلی‌متر، FR4، ضخامت 1.6mm، مس 1oz |
| فایل‌ها | [فهرست اتصال‌ها](../hardware/proto/FAM-PROTO_netlist.csv) · [فهرست نت‌ها](../hardware/proto/FAM-PROTO_nets.csv) · [فهرست خرید](../hardware/proto/FAM-PROTO_BOM.csv) |
| **نقشه شماتیک** | [PDF شش‌برگی](../hardware/proto/schematic/FAM-PROTO_schematic.pdf) و هر برگه جدا به‌صورت SVG در `hardware/proto/schematic/` |
| تولید فایل‌ها | `hardware/proto/gen_proto.py` (فهرست‌ها) و `hardware/proto/draw_proto.py` (نقشه)؛ هر دو از یک منبع، بعد از هر تغییر دوباره اجرا شوند |

## 1. چرا این برد؟

برد نهایی چهارلایه و گران‌تر است و خطا در آن هزینه دارد. این برد واسط **همان مدارها و همان قطعه‌ها**
را دارد، به‌جز میکرو و Ethernet:

| بخش | روی این برد | چه چیزی امتحان می‌شود |
|---|---|---|
| تغذیه 24V → 5V → 3.3V | ✓ همان مدار | حفاظت ورودی، مبدل LMR16006، سلف، فیدبک، دما، جریان مصرفی |
| 8 ورودی ایزوله | ✓ همان مدار | جریان، 10 تا 30 ولت، ولتاژ معکوس، ایزولاسیون |
| Watchdog خارجی TPS3823 | ✓ | پایه‌بندی، رفتار WDI، ریست |
| فلش W25Q64 و EEPROM آدرس MAC | ✓ | پایه‌بندی و Footprint |
| اندازه‌گیری 24V | ✓ | تقسیم‌کننده روی PA0 |
| میکرو، کریستال‌ها، LED ها | روی Discovery | — |
| Ethernet | ماژول W5500 | پایه‌بندی کانکتور ماژول |

> هر مشکلی که این‌جا پیدا شود، در طراحی نهایی اصلاح می‌شود؛ بعد برد چهارلایه را سفارش دهید.

## 2. نقشه بلوکی

```mermaid
flowchart LR
    PSU["24V terminal J1"] --> PWR["Sheet 1: Power<br/>protection, LMR16006 to 5V, AMS1117 to 3.3V, 24V sense"]
    INS["Input terminals J3, J4"] --> IN["Sheet 2: 8 isolated inputs<br/>PC817 x8"]
    PWR -->|+3V3| IN
    PWR -->|+3V3| WD["Sheet 3: Watchdog TPS3823,<br/>buttons, tamper, UART"]
    PWR -->|+3V3| MEM["Sheet 4: W25Q64 + 24AA02E48"]
    PWR -->|+3V3| ETH["Sheet 5: W5500 module socket"]
    IN --> J10["Sheet 6: J10 header 2x16"]
    WD --> J10
    MEM --> J10
    ETH --> J10
    PWR -->|V24_SENSE, 5V via JP2| J10
    J10 -.->|jumper wires| DISCO["STM32F4DISCOVERY"]
```

## 3. ساختار پروژه Altium

```
FAM-PROTO.PrjPcb
├── 1_Power.SchDoc
├── 2_Inputs.SchDoc
├── 3_Watchdog_UI.SchDoc
├── 4_Memory_MAC.SchDoc
├── 5_Ethernet.SchDoc
├── 6_Discovery.SchDoc
└── FAM-PROTO.PcbDoc
```

برای سادگی پروژه را **تخت (Flat)** بسازید و همه اتصال‌های بین برگه‌ها را با **Net Label** هم‌نام انجام
دهید: `Project → Project Options → Options → Net Identifier Scope = Global (Netlabels and ports global)`.
نام نت‌ها را **دقیقاً** مانند فایل [فهرست نت‌ها](../hardware/proto/FAM-PROTO_nets.csv) بگذارید
(مثلاً `+24V_P`، `+3V3`، `IN1`، `W5500_CS`).

## 4. برگه‌ها

> جدول کامل «قطعه — پایه — نت» در [FAM-PROTO_netlist.csv](../hardware/proto/FAM-PROTO_netlist.csv) است
> (در Excel باز می‌شود و با ستون Sheet فیلتر کنید). این‌جا فقط مسیر و نکته‌های هر برگه آمده است.

### 4.1. برگه 1 — تغذیه

```
J1(+24V) → F1 (PTC 0.5A) → D1 (SS34) → [+24V_P] ─┬─ D2 (TVS SMBJ33A، کاتد به +24V_P)
                                                  ├─ C1 100uF + C2 2.2uF + C3 100nF
                                                  ├─ R30 100k → [V24_SENSE] → R31 10k → GND (+ C30)
                                                  └─ U5 LMR16006 (VIN)
U5: EN ← R3 100k از +24V_P ؛ CB ↔ C4 100nF ↔ SW ؛ SW → L1 33uH → [+5V] ؛ D3 SS16 از GND به SW
    FB ← تقسیم R1 56.2k (از +5V) و R2 10k (به GND) ؛ خروجی C5، C6 22uF
[+5V] → U6 AMS1117-3.3 → [+3V3] ؛ C7 10uF ورودی ، C8 22uF تانتالیوم + C9 100nF خروجی
[+3V3] → R4 1k → LED1 سبز (PWR) → GND
[+5V] → JP2 → [DISCO_5V] (پیش‌فرض باز)
```

| نکته | توضیح |
|---|---|
| ⚠️ U5 | ترتیب پایه‌های SOT-23-6 را از دیتاشیت TI کنترل کنید (این جدول: 1 CB، 2 GND، 3 FB، 4 EN، 5 VIN، 6 SW) |
| JP2 | **باز بگذارید**: Discovery از USB خودش تغذیه می‌شود. فقط اگر Discovery را بدون USB می‌خواهید ببندید و پیش از آن راهنمای برد (UM1472) را درباره تغذیه 5V خارجی بخوانید |
| GND | GND این برد و Discovery باید با سیم‌های GND در J10 مشترک شوند |

### 4.2. برگه 2 — ورودی‌های ایزوله (8 کانال یکسان)

برای کانال n (n = 1 تا 8):

```
IN{n}+ ─ R{100+n} 4.7k (1206) ─ [N_A{n}] ─ U{100+n} PC817 پایه 1 (آند)
                                          U{100+n} پایه 2 (کاتد) ─ [N_K{n}] ─ LED{100+n} قرمز ─ IN{n}-
          D{100+n} 1N4148W: کاتد روی N_A{n}، آند روی IN{n}-
U{100+n} پایه 4 (کلکتور) ─ [IN{n}] ─ R{110+n} 10k به +3V3 ، C{110+n} 100nF به GND
U{100+n} پایه 3 (امیتر) ─ GND
```

| ترمینال | پایه‌ها |
|---|---|
| J3 | 1: IN1+ · 2: IN1- · 3: IN2+ · 4: IN2- · 5: IN3+ · 6: IN3- · 7: IN4+ · 8: IN4- |
| J4 | 1: IN5+ · 2: IN5- · 3: IN6+ · 4: IN6- · 5: IN7+ · 6: IN7- · 7: IN8+ · 8: IN8- |

**نکته Altium:** یک کانال را رسم کنید و 7 بار کپی کنید؛ بعد با `Tools → Annotation` شماره‌ها را
مطابق جدول بالا (101 تا 108 و 111 تا 118) بگذارید.

### 4.3. برگه 3 — Watchdog، دکمه‌ها، Tamper، UART

| قطعه | اتصال |
|---|---|
| U9 TPS3823-33 (SOT-23-5) | 1 RESET → کاتد D10 · 2 GND · 3 MR ← SW2 به GND · 4 WDI ← JP1 ← نت WDI · 5 VDD ← +3V3 (+ C33 100nF) |
| D10 BAT54 | آند روی NRST (به Discovery)، کاتد روی RESET تراشه U9 |
| JP1 | هنگام دیباگ باز |
| SW1 Factory | BTN_FACTORY به GND؛ RB1 10k به +3V3، CB1 100nF |
| J5 Tamper | 1 TAMPER، 2 GND؛ RT1 10k به +3V3، CT1 100nF |
| J7 UART (1×4) | 1 +3V3 · 2 DBG_TX · 3 DBG_RX · 4 GND — RX مبدل USB-Serial به پایه 2، TX آن به پایه 3 |

> ⚠️ ترتیب پایه‌های TPS3823 را با دیتاشیت TI کنترل کنید.

### 4.4. برگه 4 — فلش و آدرس MAC

| قطعه | اتصال |
|---|---|
| U3 W25Q64 (SOIC-8) | 1 FLASH_CS · 2 FLASH_MISO · 3 /WP (RF2 10k به +3V3) · 4 GND · 5 FLASH_MOSI · 6 FLASH_SCK · 7 /HOLD (RF3 10k به +3V3) · 8 +3V3 ؛ RF1 10k روی CS ، CF1 100nF |
| U4 24AA02E48 (SOT-23-5) | 1 I2C_SCL · 2 GND · 3 I2C_SDA · 4 +3V3 · 5 NC ؛ C12 100nF |
| R7، R8 | 4.7k از I2C_SCL و I2C_SDA به +3V3 |

> ⚠️ ترتیب پایه‌های 24AA02E48 در SOT-23-5 را با دیتاشیت Microchip کنترل کنید.

### 4.5. برگه 5 — سوکت ماژول W5500

سیگنال‌ها: +3V3، GND، W5500_SCK، W5500_MISO، W5500_MOSI، W5500_CS، W5500_INT، W5500_RST؛
مقاومت‌های RW1 تا RW3 (10k) از CS، INT و RST به +3V3؛ CW1 10uF و CW2 100nF کنار سوکت.

> ⚠️ **ترتیب پایه ماژول‌ها یکسان نیست.** اول ماژول را بخرید، پایه‌ها را از روی خود ماژول بخوانید و
> Footprint سوکت J9 را دقیقاً مطابق آن بسازید. ترتیب 1 تا 8 در فهرست اتصال‌ها فقط پیشنهادی است.

### 4.6. برگه 6 — کانکتور J10 به Discovery (2×16، گام 2.54mm)

هر پایه J10 با یک **سیم جامپر ماده-ماده** به پایه‌ای از Discovery وصل می‌شود که نامش روی خود برد
Discovery چاپ شده است:

| J10 | نت | Discovery | J10 | نت | Discovery |
|---|---|---|---|---|---|
| 1 | DISCO_5V | 5V (فقط با JP2) | 2 | GND | GND |
| 3 | GND | GND | 4 | GND | GND |
| 5 | W5500_CS | PA4 | 6 | W5500_SCK | PA5 |
| 7 | W5500_MISO | PA6 | 8 | W5500_MOSI | PA7 |
| 9 | W5500_INT | PC4 | 10 | W5500_RST | PC5 |
| 11 | FLASH_CS | PB12 | 12 | FLASH_SCK | PB13 |
| 13 | FLASH_MISO | PB14 | 14 | FLASH_MOSI | PB15 |
| 15 | I2C_SCL | PB6 | 16 | I2C_SDA | PB7 |
| 17 | DBG_TX | PA9 | 18 | DBG_RX | PA10 |
| 19 | IN1 | PE8 | 20 | IN2 | PE9 |
| 21 | IN3 | PE10 | 22 | IN4 | PE11 |
| 23 | IN5 | PE12 | 24 | IN6 | PE13 |
| 25 | IN7 | PE14 | 26 | IN8 | PE15 |
| 27 | TAMPER | PC13 | 28 | BTN_FACTORY | PD0 |
| 29 | WDI | PD1 | 30 | V24_SENSE | PA0 |
| 31 | NRST | NRST | 32 | GND | GND |

**روی Silkscreen کنار هر پایه J10 نام پایه Discovery را چاپ کنید** (مثلاً `PA5`) تا سیم‌کشی اشتباه نشود.
نکته‌های برد Discovery (کریستال X3، PA0، PE3، PA9) در [راهنمای راه‌اندازی](05-board-bringup.md) آمده است.

## 5. قوانین PCB

| مورد | مقدار |
|---|---|
| لایه‌ها | 2 لایه؛ لایه پایین **پر از GND** (به‌جز ناحیه ورودی‌ها) |
| ابعاد | حدود 100 × 100 mm (ارزان‌ترین اندازه رایج)، 4 سوراخ M3 در گوشه‌ها |
| عرض مسیر | 24V، 5V و 3.3V: حداقل **0.5mm** · سیگنال: 0.25mm |
| فاصله | سیگنال 0.2mm · بین +24V و بقیه 0.5mm |
| **ایزولاسیون ورودی‌ها** | ناحیه ورودی (ترمینال‌ها، R101 تا R108، LED و دیودهای 101 تا 108، پایه‌های 1 و 2 اپتوها) از بقیه برد **حداقل 3mm** فاصله داشته باشد؛ **هیچ پلیگون GND زیر این ناحیه نباشد**؛ در صورت امکان یک شکاف (Slot) 1mm زیر اپتوها |
| مبدل U5 | حلقه VIN ← C2/C3 ← U5 ← D3 ← L1 ← C5 تا حد ممکن کوچک و روی یک لایه؛ مسیر FB دور از L1 و نود SW |
| U6 | زیر Tab حداقل 2cm² مس برای دفع گرما |
| SPI | مسیرهای W5500 و فلش کوتاه، دور از L1 |
| چیدمان پیشنهادی | ترمینال‌ها (J1، J3، J4، J5) روی یک لبه · J10 روی لبه مقابل · سوکت W5500 روی لبه سوم با RJ45 بیرون‌زده |
| Silkscreen | نام هر ترمینال (`IN1+` …)، قطب‌ها، نام پایه‌های J10، نسخه برد `FAM-PROTO v0.1` |
| Test Point | +24V_P، +5V، +3V3، GND، N_SW، NRST، WDI |

## 6. پس از رسم

1. `Project → Validate PcbDoc/Project` (ERC) را اجرا کنید و خطاها را برطرف کنید.
2. **تطبیق با فهرست مرجع:** تعداد نت‌ها باید **76** و تعداد پایه‌های متصل **290** باشد (+ پایه NC تراشه U4)
   (`Reports → Netlist Status` یا خروجی `Design → Netlist For Project → Protel` و مقایسه با
   [FAM-PROTO_nets.csv](../hardware/proto/FAM-PROTO_nets.csv)).
3. `Design → Update PCB Document` و چیدمان طبق بخش 5.
4. DRC بدون خطا، بعد خروجی Gerber و Drill برای سازنده PCB.

اگر در Altium به کتابخانه قطعه‌ها دسترسی ندارید، این قطعه‌ها ساده‌اند و خودتان رسم کنید؛ یا Footprint و
Symbol را از سایت‌هایی مثل SnapEDA یا Ultra Librarian بگیرید و **پایه‌بندی را با دیتاشیت تطبیق دهید**.

## 7. فهرست خرید

فهرست کامل در [FAM-PROTO_BOM.csv](../hardware/proto/FAM-PROTO_BOM.csv) است: قطعه‌های روی PCB (گروه‌بندی‌شده
بر اساس مقدار) و در انتها **ماژول‌ها و ابزار**:

| تعداد | قلم | توضیح |
|---|---|---|
| 1 | STM32F4DISCOVERY | STM32F407G-DISC1 |
| 1 | ماژول W5500 با RJ45 | پیش از طراحی Footprint بخرید |
| 1 | مبدل USB به سریال 3.3V | CP2102 یا CH340 |
| 1 | کریستال 32.768kHz و دو خازن 6.8pF | اختیاری: برای جای X3 روی Discovery اگر خالی است؛ بدون آن فریمور RTC را روی LSI می‌برد |
| 1 | منبع تغذیه آزمایشگاهی با محدودیت جریان | برای اولین روشن کردن |
| 40 | سیم جامپر ماده-ماده 20 سانتی | J10 به Discovery |
| 1 | میکروسوئیچ درب | آزمون Tamper |
| 2 سری | یدکی قطعه‌های حساس | PC817، 1N4148W، SS34، SS16، SMBJ33A، LMR16006، AMS1117، TPS3823 |

**پیشنهاد:** قطعه‌ها را برای **دو برد** بخرید (یکی برای آزمون‌های مخرب مثل ولتاژ معکوس).
