// Dashboard action "Edit building" (buildings table, row button), for the
// administrator / installer: building data, and the Access Token on request.
// Injected by setup_thingsboard.py together with edit_building.html.
let $injector = widgetContext.$scope.$injector;
let customDialog = $injector.get(widgetContext.servicesMap.get('customDialog'));
let deviceService = $injector.get(widgetContext.servicesMap.get('deviceService'));
let attributeService = $injector.get(widgetContext.servicesMap.get('attributeService'));
const KEYS = ['name_fa', 'county', 'address', 'contact', 'phone', 'latitude', 'longitude', 'panel_brand', 'zones'];

customDialog.customDialog(htmlTemplate, EditBuildingController).subscribe();

function EditBuildingController(instance) {
    let vm = instance;
    vm.code = entityName;
    vm.error = '';
    vm.token = '';
    vm.saving = false;
    vm.form = vm.fb.group({
        name_fa: ['', [vm.validators.required]],
        county: [''],
        address: [''],
        contact: [''],
        phone: [''],
        latitude: [null, [vm.validators.min(24), vm.validators.max(40)]],
        longitude: [null, [vm.validators.min(43), vm.validators.max(64)]],
        panel_brand: [''],
        zones: [null, [vm.validators.min(0), vm.validators.max(64)]]
    });

    attributeService.getEntityAttributes(entityId, 'SERVER_SCOPE', KEYS).subscribe(function (list) {
        const v = {};
        (list || []).forEach(function (a) { v[a.key] = a.value; });
        vm.form.patchValue(v);
    });

    vm.cancel = function () { vm.dialogRef.close(null); };
    vm.copy = function () { if (navigator.clipboard) { navigator.clipboard.writeText(vm.token); } };

    vm.showToken = function () {
        deviceService.getDeviceCredentials(entityId.id).subscribe(function (cred) { vm.token = cred.credentialsId; });
    };

    vm.save = function () {
        vm.error = '';
        if (vm.saving) return;
        if (vm.form.invalid) { vm.form.markAllAsTouched(); return; }
        vm.saving = true;
        const v = vm.form.value;
        const attrs = KEYS.map(function (k) {
            const x = v[k];
            return { key: k, value: x === null || x === undefined ? '' : (typeof x === 'string' ? x.trim() : x) };
        });
        attributeService.saveEntityAttributes(entityId, 'SERVER_SCOPE', attrs).subscribe(function () {
            // the label is what ThingsBoard lists show next to the code
            deviceService.getDevice(entityId.id).subscribe(function (d) {
                d.label = v.name_fa.trim();
                deviceService.saveDevice(d).subscribe(function () {
                    widgetContext.updateAliases();
                    vm.dialogRef.close(null);
                }, fail);
            }, fail);
        }, fail);
    };

    function fail(e) {
        vm.saving = false;
        vm.error = 'ذخیره انجام نشد. ' + (e && e.error && e.error.message ? e.error.message : '');
    }
}
