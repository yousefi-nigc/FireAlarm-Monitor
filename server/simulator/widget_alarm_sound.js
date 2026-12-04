/*
 * FAM alarm sound - ThingsBoard static widget (controller script).
 * Loaded by setup_thingsboard.py as widget type "fam_alarm_sound".
 *
 * Every 3 s it asks ThingsBoard for alarms that are active AND not yet
 * acknowledged:
 *   CRITICAL (fire)               -> siren, every second, until "Ack"
 *   MAJOR (fault, connection lost) -> short double beep every 10 s
 * Browsers only allow sound after a click on the page, so the operator
 * clicks the widget once after opening the dashboard; until then it flashes
 * red when there is an alarm. Sound is generated (Web Audio), no files.
 */
self.onInit = function () {
    var root = self.ctx.$container[0];
    var box = root.querySelector('.fam-snd');
    var stateEl = root.querySelector('.fam-snd-state');
    var countEl = root.querySelector('.fam-snd-count');
    var s = self.famSound = { audio: null, on: false, critical: 0, major: 0, tick: 0, timers: [] };

    function tone(freqFrom, freqTo, start, dur, vol) {
        var a = s.audio, o = a.createOscillator(), g = a.createGain(), t = a.currentTime + start;
        o.type = 'square';
        o.frequency.setValueAtTime(freqFrom, t);
        o.frequency.linearRampToValueAtTime(freqTo, t + dur);
        g.gain.setValueAtTime(0.0001, t);
        g.gain.exponentialRampToValueAtTime(vol, t + 0.02);
        g.gain.setValueAtTime(vol, t + dur - 0.03);
        g.gain.exponentialRampToValueAtTime(0.0001, t + dur);
        o.connect(g); g.connect(a.destination);
        o.start(t); o.stop(t + dur + 0.01);
    }
    function siren() { tone(650, 1250, 0, 0.45, 0.25); tone(1250, 650, 0.5, 0.45, 0.25); }
    function beep() { tone(880, 880, 0, 0.15, 0.2); tone(880, 880, 0.25, 0.15, 0.2); }

    function render() {
        var alarm = s.critical > 0 ? 'crit' : (s.major > 0 ? 'major' : 'ok');
        box.className = 'fam-snd ' + alarm + (s.on ? ' on' : ' off');
        stateEl.textContent = s.on ? 'صدای آلارم: روشن'
            : 'صدای آلارم خاموش — برای روشن کردن کلیک کنید';
        countEl.textContent = s.critical > 0 ? 'آتش‌سوزی تأییدنشده: ' + s.critical
            : (s.major > 0 ? 'خرابی/قطع تأییدنشده: ' + s.major : 'بدون هشدار تأییدنشده');
    }

    function count(severity, done) {
        var url = '/api/v2/alarms?pageSize=1&page=0&statusList=ACTIVE&statusList=UNACK&severityList=' + severity;
        self.ctx.http.get(url).subscribe(function (r) { done(r && r.totalElements ? r.totalElements : 0); },
                                         function () { /* keep the last value */ });
    }
    function poll() {
        count('CRITICAL', function (n) { s.critical = n; render(); });
        count('MAJOR', function (n) { s.major = n; render(); });
    }

    box.addEventListener('click', function () {
        if (!s.audio) {
            var AC = window.AudioContext || window.webkitAudioContext;
            s.audio = new AC();
        }
        s.audio.resume();
        s.on = !s.on;
        if (s.on) { beep(); }             // confirms the speaker works
        render();
    });

    s.timers.push(setInterval(poll, 3000));
    s.timers.push(setInterval(function () {
        s.tick++;
        if (!s.on || !s.audio) return;
        if (s.critical > 0) siren();
        else if (s.major > 0 && s.tick % 10 === 0) beep();
    }, 1000));
    poll();
    render();
};

self.onDestroy = function () {
    var s = self.famSound;
    if (!s) return;
    s.timers.forEach(clearInterval);
    if (s.audio) s.audio.close();
};
