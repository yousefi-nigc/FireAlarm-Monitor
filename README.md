# FireAlarm-Monitor

سامانه پایش از راه دور کنترل پنل‌های اعلام حریق کانونشنال از طریق شبکه داخلی (LAN).

فاز اول: حدود 100 ساختمان شرکت گاز استان تهران.

## ساختار سامانه

1. **برد Gateway ساختمان:** کنار هر پنل نصب می‌شود، وضعیت پنل را می‌خواند و برای سرور می‌فرستد.
2. **سرور مرکزی:** ThingsBoard روی ماشین مجازی داخلی شرکت، با پروتکل MQTT.
3. **داشبورد وب:** نقشه ساختمان‌ها، هشدارها، تاریخچه رویدادها و سطح دسترسی کاربران.

## ساختار پوشه‌ها

| پوشه | محتوا |
|---|---|
| `docs/` | اسناد طراحی |
| `hardware/bom/` | فهرست قطعات |
| `hardware/pcb/` | شماتیک و PCB |
| `firmware/` | فریمور برد (STM32F407 + W5500) |
| `server/` | تنظیمات سرور و داشبورد |
| `survey/` | فرم بازدید پنل‌ها |

## اسناد

- [مشخصات فنی برد — نسخه 0.1](docs/01-hardware-spec.md)
- [طراحی شماتیک — نسخه 0.1 (برای Altium)](docs/03-schematic-design.md)
- [تخصیص پایه‌های STM32F407VGT6](hardware/schematic/STM32F407VGT6_pinmap.csv)
- [فهرست قطعات — نسخه 0.2](hardware/bom/BOM_v0.2.csv) (نسخه قبلی: [v0.1](hardware/bom/BOM_v0.1.csv))
- [فرم بازدید پنل‌ها — نسخه 0.1](survey/Panel_Survey_v0.1.xlsx) (Excel)
- [قالب پیام‌های برد و سرور](docs/04-message-format.md)
- [فریمور برد — لایه کاربردی و راهنمای اتصال](firmware/README.md)
- [راهنمای راه‌اندازی برد (Bring-up) و برگه ثبت نتایج](docs/05-board-bringup.md)
- [برد واسط نمونه اولیه FAM-PROTO و فهرست خرید](docs/06-prototype-carrier.md) — [پروژه KiCad](hardware/proto/kicad/README.md)
- [سرور و داشبورد نمایشی با شبیه‌ساز 100 ساختمان](server/README.md)
- [پیشنهاد طرح پژوهشی — نسخه 0.1](docs/02-project-proposal.docx) (Word) — [نسخه PDF](docs/02-project-proposal.pdf)
