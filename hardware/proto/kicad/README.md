# پروژه KiCad برد نمونه FAM-PROTO

| مورد | مقدار |
|---|---|
| نسخه KiCad | ساخته‌شده برای KiCad 8 به بعد؛ با **KiCad 10.0.8** باز و بررسی شده |
| فایل اصلی | `FAM-PROTO.kicad_pro` |
| برگه‌ها | ریشه + 6 برگه: Power، Inputs، Watchdog_UI، Memory_MAC، Ethernet، Discovery |
| نسخه چاپی | `FAM-PROTO_kicad.pdf` (خروجی خود KiCad) |

## وضعیت بررسی

| بررسی | نتیجه |
|---|---|
| ERC خود KiCad | **0 خطا، 0 هشدار** |
| Netlist خروجی KiCad در برابر فهرست مرجع | **یکسان** — 85 نت، 311 پایه متصل (+ پایه NC تراشه U4) |
| پایه‌بندی LMR16006، TPS3823، AMS1117، W25Q، 24AA02E48، PC817 | از **کتابخانه رسمی KiCad**؛ با طراحی ما یکسان بود |
| **PCB** (`FAM-PROTO.kicad_pcb`) | چیده و مسیرکشی‌شده؛ DRC خود KiCad: **0 خطا، 0 اتصال باز**؛ Parity با شماتیک: **0 اختلاف** |

## باز کردن

1. در KiCad: `File → Open Project` → `FAM-PROTO.kicad_pro`
2. **Schematic Editor**: برگه‌ها را از پنل Hierarchy (سمت چپ) باز کنید. اتصال‌ها با **Global Label** است؛
   برچسب‌های هم‌نام در همه برگه‌ها به هم وصل‌اند.
3. **PCB Editor**: برد آماده است (چیدمان، مسیرها، صفحه‌های GND). نمای سه‌بعدی: `View → 3D Viewer` (Alt+3).

## PCB

| مورد | مقدار |
|---|---|
| ابعاد و لایه | 100 × 100 mm، دولایه، 1.6mm، مس 1oz |
| Net Class ها | Default 0.25/0.2 · Power (GND، +5V، +3V3، W5500_VCC، DISCO_5V) 0.5mm · HV24 (+24V_IN، N_F1، +24V_P، N_SW) 0.6mm · Field (سمت ورودی‌ها) 0.3mm |
| ایزولاسیون ورودی‌ها | قانون `FAM-PROTO.kicad_dru`: هر مس سمت ورودی (Field) از بقیه مس‌ها **حداقل 3mm**؛ صفحه GND بالای خط y = 28.5mm نیست |
| مسیرکشی | سمت ورودی با دست (اسکریپت) و قفل‌شده؛ بقیه با Freerouting؛ GND با صفحه مسی دو طرف و Via |
| فایل‌های ساخت | پوشه [`hardware/pcb`](../../pcb/) — `FAM-PROTO_gerbers.zip` برای سازنده PCB، تصویر سه‌بعدی بالا و پایین، `FAM-PROTO_top.svg` (نقشه مونتاژ) |

### ساخت دوباره

```
"C:\Program Files\KiCad\10.0\bin\python.exe" gen_pcb.py   # چیدمان + مسیرکشی (حدود 5 دقیقه)
python check_pcb.py                                          # DRC + Parity + Gerber و تصویرها
```

`gen_pcb.py` به Freerouting 1.9 و Java 17 نیاز دارد (مسیرها در بالای اسکریپت).

## Footprint ها (قابل تغییر در KiCad)

| قطعه | Footprint |
|---|---|
| مقاومت‌ها و خازن‌های کوچک | 0603 (R101 تا R108 در 1206) |
| J9 (سوکت W5500) | `PinSocket_1x08` — **پیش از سفارش با ماژول خودتان تطبیق دهید** |
| JP3 | `PinHeader_1x03` (انتخاب تغذیه ماژول W5500) |
| C1 / C8 | `CP_Elec_8x10` / تانتالیوم `EIA-3528` |
| L1 | `L_Bourns-SRN6028` (6×6mm، 33uH با جریان 1A به بالا) |
| U101 تا U108 | `SMDIP-4_W9.53mm` (اگر PC817 سوراخ‌دار می‌خرید: `DIP-4_W7.62mm`) |
| ترمینال‌ها | Phoenix MKDS گام 5.08mm |
| J10 | `PinHeader_2x16_P2.54mm_Vertical` |

## تغییر مدار

این فایل‌ها با `hardware/proto/gen_kicad.py` از `gen_proto.py` ساخته شده‌اند و با `check_kicad.py`
بررسی می‌شوند:

```
python gen_proto.py      # فهرست‌ها (CSV) از منبع
python gen_kicad.py      # ساخت دوباره شماتیک KiCad
python check_kicad.py    # ERC و مقایسه Netlist با کمک kicad-cli
```

> **مهم:** از وقتی شروع به ویرایش شماتیک یا PCB در خود KiCad کردید، **فایل‌های KiCad مرجع اصلی می‌شوند**؛
> `gen_kicad.py` و `gen_pcb.py` را دیگر اجرا نکنید چون تغییرات دستی شما را بازنویسی می‌کنند
> (`gen_pcb.py` فایل `.kicad_pcb` را از نو می‌سازد).
