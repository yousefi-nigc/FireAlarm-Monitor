// Dashboard action "Add building" (buildings table, header button), for the
// administrator / installer. Creates the device (profile FAM-GW = alarm
// rules), saves the building data, gives it to the control room and shows the
// Access Token to enter on the board's web page.
// Injected by setup_thingsboard.py together with add_building.html.
let $injector = widgetContext.$scope.$injector;
let customDialog = $injector.get(widgetContext.servicesMap.get('customDialog'));
let deviceService = $injector.get(widgetContext.servicesMap.get('deviceService'));
let attributeService = $injector.get(widgetContext.servicesMap.get('attributeService'));
const CONTROL_ROOM = 'اتاق کنترل';
const KEYS = ['name_fa', 'county', 'address', 'contact', 'phone', 'latitude', 'longitude', 'panel_brand', 'zones'];

customDialog.customDialog(htmlTemplate, AddBuildingController).subscribe();

function AddBuildingController(instance) {
    let vm = instance;
    vm.step = 'form';
    vm.error = '';
    vm.token = '';
    vm.code = '';
    vm.saving = false;
    vm.form = vm.fb.group({
        code: ['', [vm.validators.required, vm.validators.pattern(/^[A-Za-z0-9_-]{1,15}$/)]],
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

    vm.cancel = function () { vm.dialogRef.close(null); };
    vm.copy = function () { if (navigator.clipboard) { navigator.clipboard.writeText(vm.token); } };

    vm.save = function () {
        vm.error = '';
        if (vm.saving) return;
        if (vm.form.invalid) { vm.form.markAllAsTouched(); return; }
        const v = vm.form.value;
        vm.code = v.code.trim();
        vm.saving = true;
        vm.form.disable();
        deviceService.saveDevice({ name: vm.code, type: 'FAM-GW', label: v.name_fa.trim() }).subscribe(
            function (device) {
                const attrs = KEYS.filter(function (k) { return v[k] !== null && v[k] !== ''; })
                                  .map(function (k) { return { key: k, value: typeof v[k] === 'string' ? v[k].trim() : v[k] }; });
                attributeService.saveEntityAttributes(device.id, 'SERVER_SCOPE', attrs).subscribe(
                    function () { toControlRoom(device, function () { showToken(device); }); },
                    fail);
            },
            fail);
    };

    function toControlRoom(device, done) {
        widgetContext.http.get('/api/customers?pageSize=50&page=0&textSearch=' + encodeURIComponent(CONTROL_ROOM)).subscribe(
            function (page) {
                const c = (page.data || []).find(function (x) { return x.title === CONTROL_ROOM; });
                if (!c) { done(); return; }
                widgetContext.http.post('/api/customer/' + c.id.id + '/device/' + device.id.id, null)
                    .subscribe(function () { done(); }, function () { done(); });
            },
            function () { done(); });
    }

    function showToken(device) {
        deviceService.getDeviceCredentials(device.id.id).subscribe(function (cred) {
            vm.token = cred.credentialsId;
            vm.step = 'done';
            widgetContext.updateAliases();
        }, fail);
    }

    function fail(e) {
        vm.saving = false;
        vm.form.enable();
        const msg = e && e.error && e.error.message ? e.error.message : '';
        vm.error = /already exists/i.test(msg) ? 'ساختمانی با این کد از قبل وجود دارد.'
                                                : ('ذخیره انجام نشد. ' + msg);
    }
}
