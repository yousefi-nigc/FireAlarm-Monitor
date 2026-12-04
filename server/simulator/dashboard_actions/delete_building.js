// Dashboard action "Delete building" (buildings table, row button), for the
// administrator. Deletes the device and its history after a confirmation.
let $injector = widgetContext.$scope.$injector;
let dialogs = $injector.get(widgetContext.servicesMap.get('dialogs'));
let deviceService = $injector.get(widgetContext.servicesMap.get('deviceService'));

dialogs.confirm('حذف ساختمان ' + entityName,
    'ساختمان ' + entityName + ' و همه سوابق و هشدارهای آن حذف می‌شود و برگشت‌پذیر نیست. برد این ساختمان دیگر وصل نمی‌شود. حذف شود؟',
    'انصراف', 'حذف').subscribe(function (ok) {
    if (!ok) return;
    deviceService.deleteDevice(entityId.id).subscribe(
        function () { widgetContext.updateAliases(); },
        function () { dialogs.alert('خطا', 'حذف انجام نشد. دوباره امتحان کنید.', 'بستن').subscribe(); });
});
