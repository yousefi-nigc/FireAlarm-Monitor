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
| Netlist خروجی KiCad در برابر فهرست مرجع | **یکسان** — 76 نت، 290 پایه متصل (+ پایه NC تراشه U4) |
| پایه‌بندی LMR16006، TPS3823، AMS1117، W25Q، 24AA02E48، PC817 | از **کتابخانه رسمی KiCad**؛ با طراحی ما یکسان بود |

## باز کردن

1. در KiCad: `File → Open Project` → `FAM-PROTO.kicad_pro`
2. **Schematic Editor**: برگه‌ها را از پنل Hierarchy (سمت چپ) باز کنید. اتصال‌ها با **Global Label** است؛
   برچسب‌های هم‌نام در همه برگه‌ها به هم وصل‌اند.
3. **PCB Editor** → `Tools → Update PCB from Schematic` (کلید **F8**) → همه قطعه‌ها با Footprint و
   Ratsnest (خطوط اتصال) روی PCB می‌آیند.

## گام‌های PCB

1. **قبل از هر چیز:** ماژول W5500 را بخرید و ترتیب پایه‌های J9 را در برگه Ethernet و Footprint آن
   (فعلاً `PinSocket_1x08`) مطابق ماژول کنید.
2. **Board Setup**: دولایه، ضخامت 1.6mm، Clearance 0.2mm، عرض مسیر پیش‌فرض 0.25mm؛ یک Net Class
   «Power» با عرض 0.5mm برای `+24V_IN`، `+24V_P`، `+5V`، `+3V3`، `GND`.
3. لبه برد (Edge.Cuts) حدود 100 × 100 mm؛ چهار سوراخ H1 تا H4 در گوشه‌ها.
4. چیدمان و قوانین ایزولاسیون طبق [راهنمای برد نمونه](../../../docs/06-prototype-carrier.md) بخش 5.
5. DRC بدون خطا → `File → Fabrication Outputs → Gerbers` و `Drill Files`.

## Footprint ها (قابل تغییر در KiCad)

| قطعه | Footprint |
|---|---|
| مقاومت‌ها و خازن‌های کوچک | 0603 (R101 تا R108 در 1206) |
| C1 / C8 | `CP_Elec_8x10` / تانتالیوم `EIA-3528` |
| L1 | `L_Bourns-SRN6028` (6×6mm، 33uH با جریان 1A به بالا) |
| U101 تا U108 | `SMDIP-4_W9.53mm` (اگر PC817 سوراخ‌دار می‌خرید: `DIP-4_W7.62mm`) |
| ترمینال‌ها | Phoenix MKDS گام 5.08mm |
| J10 | `PinHeader_2x16_P2.54mm_Vertical` |

## تغییر مدار

این فایل‌ها با `hardware/proto/gen_kicad.py` از `gen_proto.py` ساخته شده‌اند و با `check_kicad.py`
بررسی می‌شوند:

```
python gen_kicad.py      # ساخت دوباره پروژه KiCad
python check_kicad.py    # ERC و مقایسه Netlist با کمک kicad-cli
```

> **مهم:** از وقتی شروع به ویرایش شماتیک در خود KiCad کردید، **فایل‌های KiCad مرجع اصلی می‌شوند**؛
> `gen_kicad.py` را دیگر اجرا نکنید چون تغییرات دستی شما را بازنویسی می‌کند. چیدمان و مسیرکشی PCB
> (`.kicad_pcb`) را این اسکریپت هرگز تغییر نمی‌دهد.
