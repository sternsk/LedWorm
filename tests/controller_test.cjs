const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const script = fs.readFileSync(`${__dirname}/../src/index.html`, 'utf8').match(/<script>([\s\S]*?)<\/script>/)[1];
function client(options = {}) {
    const nodes = {};
    const sockets = [];
    const intervals = new Map();
    const timeouts = [];
    const window = {location:{protocol:'http:',host:'ledworm.test:8080',replace(value){window.destination=value;}}, addEventListener(){}};
    window.confirm = options.confirm || (() => false);
    class WebSocket {
        static OPEN = 1;
        constructor(url) { this.url = url; this.readyState = 1; this.sent = []; sockets.push(this); }
        send(value) { this.sent.push(JSON.parse(value)); }
    }
    vm.runInNewContext(script, {
        window, WebSocket, fetch: options.fetch,
        document:{createElement(tag) { return {tagName:tag}; }, getElementById(id) {
            return nodes[id] ??= {style:{},disabled:true,textContent:'',value:'63',listeners:{},
                options:[],appendChild(option){this.options.push(option);},
                addEventListener(type, callback){this.listeners[type] = callback;}};
        }},
        DOMParser: options.DOMParser,
        createImageBitmap: options.createImageBitmap,
        setInterval(fn) { const id = intervals.size + 1; intervals.set(id,fn); return id; },
        clearInterval(id) { intervals.delete(id); },
        setTimeout(fn) { if (options.immediateTimers) fn(); else timeouts.push(fn); },
        clearTimeout() {}
    });
    window.onload();
    const socket = sockets[0]; socket.onopen();
    const receive = (state) => socket.onmessage({data:JSON.stringify({type:'player_state', ...state})});
    return {nodes,sockets,socket,intervals,timeouts,receive,window};
}
const a = client(), b = client();
assert.equal(a.socket.url, 'ws://ledworm.test:8080/ws');
assert.equal(a.socket.sent[0].type, 'state');
a.receive({id:1,score:0,length:8,brightness:63,count:2,marquee_speed:8,
    matrix_width:16,matrix_height:16,chimes_available:true,
    custom_melody_available:false,custom_melody_hourly:false});
b.receive({id:2,score:7,length:8,brightness:200,count:2});
assert.equal(a.nodes['worm-score'].textContent, 0);
assert.equal(b.nodes['worm-score'].textContent, 7);
assert.equal(a.nodes['worm-length'].textContent, 8);
assert.equal(a.nodes['value-slider'].disabled, false);
assert.equal(a.nodes['marquee-send'].disabled, false);
assert.equal(a.nodes['marquee-speed'].disabled, false);
assert.equal(a.nodes['marquee-file-send'].disabled, false);
assert.equal(a.nodes['marquee-speed'].value, 8);
assert.equal(a.nodes['marquee-speed-value'].textContent, '8 Pixel/s');
assert.equal(a.nodes['image-send'].disabled, false);
assert.equal(a.nodes['image-preview'].width, 16);
assert.equal(a.nodes['image-preview'].height, 16);
assert.equal(a.nodes['image-preview'].style.aspectRatio, '16 / 16');
assert.match(a.nodes['image-size-help'].textContent, /16 × 16/);
assert.equal(a.nodes['clock-enabled'].disabled, false);
assert.equal(a.nodes['snowflake-enabled'].disabled, false);
assert.equal(a.nodes['christmas-poem-enabled'].disabled, false);
assert.equal(a.nodes['christmas-poem-next'].disabled, true);
assert.equal(a.nodes['alarm-enabled'].disabled, false);
assert.equal(a.nodes['alarm-time'].disabled, false);
assert.equal(a.nodes['chime-section'].hidden, false);
assert.equal(a.nodes['chime-1'].disabled, false);
a.nodes['chime-2'].listeners.click();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))), {type:'chime',chime:2});
assert.equal(a.nodes['melody-record'].disabled, false);
a.nodes['melody-record'].listeners.click();
a.nodes['chime-1'].listeners.click();
a.nodes['chime-3'].listeners.click();
a.nodes['melody-record'].listeners.click();
const recorded = JSON.parse(JSON.stringify(a.socket.sent.at(-1)));
assert.equal(recorded.type, 'chime_melody');
assert.deepEqual(recorded.notes.map(note => note.chime), [1, 3]);
assert.ok(recorded.notes.every(note => Number.isInteger(note.delay) && note.delay >= 0 && note.delay <= 5000));
a.receive({id:1,score:0,length:8,brightness:63,count:2,chimes_available:true,
    custom_melody_available:true,custom_melody_hourly:false});
a.nodes['melody-play'].listeners.click();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))), {type:'chime_melody_play'});
a.nodes['melody-hourly'].checked = true;
a.nodes['melody-hourly'].listeners.change();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'chime_melody_hourly',enabled:true});
a.nodes['alarm-time'].value = '06:45';
a.nodes['alarm-enabled'].checked = true;
a.nodes['alarm-enabled'].listeners.change();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'alarm',enabled:true,hour:6,minute:45});
a.nodes['clock-enabled'].checked = true;
a.nodes['clock-enabled'].listeners.change();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'clock',enabled:true});
a.nodes['snowflake-enabled'].checked = true;
a.nodes['snowflake-enabled'].listeners.change();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'snowflake',enabled:true});
assert.equal(a.nodes['clock-enabled'].checked, false);
a.nodes['marquee-text'].value = 'HELLO 42!';
a.nodes['marquee-text'].listeners.input();
assert.equal(a.nodes['clock-enabled'].checked, false);
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'snowflake',enabled:false});
a.nodes['marquee-form'].onsubmit({preventDefault(){}});
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'marquee_text',text:'HELLO 42!'});
assert.match(a.nodes['marquee-status'].textContent, /angezeigt/);
a.nodes['marquee-speed'].value = '14';
a.nodes['marquee-speed'].listeners.input();
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'marquee_speed',speed:14});
assert.equal(a.nodes['marquee-speed-value'].textContent, '14 Pixel/s');
a.nodes['marquee-text'].value = '';
a.nodes['marquee-form'].onsubmit({preventDefault(){}});
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))),
    {type:'marquee_text',text:''});
a.nodes['marquee-text'].value = 'Grüße';
const beforeInvalidText = a.socket.sent.length;
a.nodes['marquee-form'].onsubmit({preventDefault(){}});
assert.equal(a.socket.sent.length, beforeInvalidText);
a.nodes['value-slider'].listeners.input({target:{value:'0'}});
assert.deepEqual(JSON.parse(JSON.stringify(a.socket.sent.at(-1))), {type:'value',value:0});
assert.equal(a.nodes['brightness-preview'].textContent, 0);
// Confirmed brightness only changes when the server acknowledges it.
assert.equal(a.nodes['worm-brightness'].textContent, '63 (25 %)');
a.receive({id:1,score:1,length:9,brightness:0,count:2,clock_enabled:true,
    alarm_enabled:true,alarm_hour:8,alarm_minute:5});
assert.equal(a.nodes['worm-length'].textContent, 9);
assert.equal(b.nodes['worm-length'].textContent, 8);
assert.equal(a.nodes['worm-score'].textContent, 1);
assert.equal(b.nodes['worm-score'].textContent, 7);
assert.equal(a.nodes['worm-brightness'].textContent, '0 (0 %)');
assert.equal(a.nodes['clock-enabled'].checked, true);
assert.equal(a.nodes['alarm-enabled'].checked, true);
assert.equal(a.nodes['alarm-time'].value, '08:05');
assert.equal(b.nodes['worm-brightness'].textContent, '200 (78 %)');
assert.deepEqual(b.socket.sent.map(message => message.type),
    ['state', 'sleep_schedule_get', 'poem_titles']);
a.socket.onmessage({data:'invalid json'});
a.intervals.values().next().value();
assert.equal(a.socket.sent.at(-1).type, 'state');
a.socket.readyState = 3; a.socket.onclose();
assert.equal(a.intervals.size, 0);
assert.equal(a.nodes['value-slider'].disabled, true);
assert.equal(a.nodes['marquee-send'].disabled, true);
assert.equal(a.nodes['marquee-speed'].disabled, true);
assert.equal(a.nodes['marquee-file-send'].disabled, true);
assert.equal(a.nodes['image-send'].disabled, true);
assert.equal(a.nodes['clock-enabled'].disabled, true);
assert.equal(a.nodes['snowflake-enabled'].disabled, true);
assert.equal(a.nodes['christmas-poem-enabled'].disabled, true);
assert.equal(a.nodes['christmas-poem-next'].disabled, true);
assert.equal(a.nodes['alarm-enabled'].disabled, true);
assert.equal(a.nodes['alarm-time'].disabled, true);
assert.equal(a.nodes['chime-1'].disabled, true);
assert.equal(a.nodes['melody-record'].disabled, true);
assert.equal(a.nodes['melody-play'].disabled, true);
assert.equal(a.nodes['worm-score'].textContent, '–');
assert.equal(a.nodes['worm-brightness'].textContent, '–');
const sentBefore = a.socket.sent.length;
a.nodes['value-slider'].listeners.input({target:{value:'255'}});
assert.equal(a.socket.sent.length, sentBefore);
a.timeouts[0]();
assert.equal(a.sockets.length, 2);
assert.equal(a.nodes['value-slider'].disabled, true);
console.log('PASS: per-client telemetry, numeric brightness commands, server confirmation, disconnect/reconnect');

const modeClient = client();
const modeState = {id:1,x:0,y:0,length:8,brightness:63,count:1};
modeClient.receive({...modeState, can_reset_wifi:false});
assert.equal(modeClient.nodes['wifi-reset-section'].hidden, false);
assert.equal(modeClient.nodes['wifi-reset'].disabled, false);
assert.equal(modeClient.nodes['wifi-reset'].textContent, 'WLAN-Auswahl');
modeClient.receive({...modeState, can_reset_wifi:true});
assert.equal(modeClient.nodes['wifi-reset-section'].hidden, false);
assert.equal(modeClient.nodes['wifi-reset'].disabled, false);
assert.equal(modeClient.nodes['wifi-reset'].textContent, 'WLAN zurücksetzen');
modeClient.socket.onclose();
assert.equal(modeClient.nodes['wifi-reset-section'].hidden, true);
assert.equal(modeClient.nodes['wifi-reset'].disabled, true);
console.log('PASS: Wi-Fi button selects setup offline, resets in station mode, hides on disconnect');

(async () => {
    const state = {id:1,x:0,y:0,length:8,brightness:63,count:1,can_reset_wifi:false};
    const selectionRequests = [];
    let polls = 0;
    const selection = client({confirm:()=>true, immediateTimers:true, fetch:async (url, options) => {
        selectionRequests.push({url,options});
        if (url === '/setup') return {ok:++polls >= 2};
        assert.equal(url, '/api/wifi/select');
        assert.equal(options.method, 'POST');
        return {ok:true};
    }});
    selection.receive(state);
    await selection.nodes['wifi-reset'].listeners.click();
    assert.equal(selection.window.destination, '/setup');
    assert.equal(selectionRequests.length, 3);
    assert.equal(selection.nodes['wifi-reset'].disabled, true);
    selection.socket.onclose();
    assert.equal(selection.sockets.length, 1);
    for (const fetch of [async()=>({ok:false}), async()=>{throw new Error('offline');}]) {
        const failedSelection = client({confirm:()=>true, immediateTimers:true, fetch});
        failedSelection.receive(state);
        await failedSelection.nodes['wifi-reset'].listeners.click();
        assert.equal(failedSelection.nodes['wifi-reset'].disabled, false);
        assert.match(failedSelection.nodes['wifi-reset-status'].textContent, /nicht bestätigt/);
    }
    console.log('PASS: offline WLAN selection, readiness retry, redirect and errors');
    let requests = 0;
    const cancelled = client({fetch: async () => { requests++; }});
    cancelled.nodes['wifi-reset'].disabled = false;
    await cancelled.nodes['wifi-reset'].listeners.click();
    assert.equal(requests, 0);

    const reset = client({confirm: () => true, fetch: async (url, options) => {
        requests++;
        assert.equal(url, '/api/wifi/reset');
        assert.equal(options.method, 'POST');
        assert.equal(options.headers['X-LedWorm-Reset'], 'confirm');
        return {ok:true};
    }});
    reset.nodes['wifi-reset'].disabled = false;
    await reset.nodes['wifi-reset'].listeners.click();
    assert.equal(requests, 1);
    assert.equal(reset.nodes['wifi-reset'].disabled, true);
    assert.match(reset.nodes['wifi-reset-status'].textContent, /LedWorm-Setup/);
    reset.socket.onclose();
    assert.equal(reset.timeouts.length, 0);

    for (const fetch of [async () => ({ok:false}), async () => { throw new Error('offline'); }]) {
        const failed = client({confirm: () => true, fetch});
        failed.nodes['wifi-reset'].disabled = false;
        await failed.nodes['wifi-reset'].listeners.click();
        assert.equal(failed.nodes['wifi-reset'].disabled, false);
        assert.match(failed.nodes['wifi-reset-status'].textContent, /nicht bestätigt/);
    }
    console.log('PASS: Wi-Fi reset cancellation, POST, success, disconnect and failures');

    const poemUrls = [];
    const poem = client({
        fetch: async url => {
            poemUrls.push(url);
            return {ok:true, json:async () => ({parse:{text:{'*':'poem'}}})};
        },
        DOMParser: class {
            parseFromString() {
                return {querySelectorAll:selector => selector === '.poem'
                    ? [{cloneNode() {
                        let metadataRemoved = false;
                        return {
                            querySelectorAll(selector) {
                                assert.match(selector, /ws-noexport/);
                                assert.match(selector, /zeilennummer/);
                                assert.match(selector, /sup\.reference/);
                                return [{remove() { metadataRemoved = true; }}];
                            },
                            get textContent() {
                                return metadataRemoved
                                    ? 'First line\n7\nSecond [12] line'
                                    : '[5]First line\n7\nSecond [12] line';
                            }
                        };
                    }}] : []};
            }
        }
    });
    poem.nodes['christmas-poem-enabled'].checked = true;
    poem.nodes['christmas-poem-enabled'].listeners.change();
    await new Promise(setImmediate);
    assert.equal(poem.nodes['christmas-poem-next'].disabled, false);
    assert.equal(poem.socket.sent.at(-1).type, 'poem_settings');
    assert.equal(poem.nodes['christmas-poem-preview'].hidden, false);
    assert.equal(poem.nodes['christmas-poem-preview'].textContent, 'First line\nSecond line');
    poem.nodes['christmas-poem-title'].value = 'New validated poem';
    await poem.nodes['christmas-poem-add'].listeners.click();
    poem.socket.onmessage({data:JSON.stringify({type:'poem_title_saved',title:'New validated poem'})});
    assert.match(poem.nodes['christmas-poem-status'].textContent, /dauerhaft auf LedWorm gespeichert/);
    assert.equal(poem.nodes['christmas-poem-select'].value, '13');
    const newPoemUrl = poemUrls.at(-1);
    assert.match(newPoemUrl, /New%20validated%20poem/);
    poem.nodes['christmas-poem-title'].value = 'New validated poem';
    await poem.nodes['christmas-poem-add'].listeners.click();
    assert.match(poem.nodes['christmas-poem-status'].textContent, /bereits in der Liste/);
    assert.equal(poemUrls.at(-1), newPoemUrl);
    const firstPoemUrl = poemUrls.at(-1);
    poem.nodes['christmas-poem-select-button'].listeners.click();
    assert.deepEqual(JSON.parse(JSON.stringify(poem.socket.sent.filter(message =>
        message.type === 'marquee_text').at(-1))),
        {type:'marquee_text',text:'First line Second line'});
    poem.nodes['christmas-poem-next'].listeners.click();
    await new Promise(setImmediate);
    assert.equal(poem.nodes['christmas-poem-next'].disabled, false);
    assert.notEqual(poemUrls.at(-1), firstPoemUrl);
    assert.match(poem.nodes['christmas-poem-status'].textContent, /Quelle/);
    assert.deepEqual(JSON.parse(JSON.stringify(poem.socket.sent.filter(message =>
        message.type === 'marquee_text').at(-1))),
        {type:'marquee_text',text:'First line Second line'});
    poem.nodes['christmas-poem-enabled'].checked = false;
    poem.nodes['christmas-poem-enabled'].listeners.change();
    assert.equal(poem.nodes['christmas-poem-preview'].hidden, true);
    assert.equal(poem.nodes['christmas-poem-preview'].textContent, '');
    console.log('PASS: daily poem can be changed while it is running');

    let uploadedImage;
    const image = client({
        createImageBitmap: async () => ({width:10,height:10,close(){}}),
        fetch: async (url, options) => {
            assert.equal(url, '/api/image');
            uploadedImage = options.body;
            return {ok:true};
        }
    });
    image.receive({...state, matrix_width:3, matrix_height:2});
    const drawCalls = [];
    image.nodes['image-preview'].getContext = () => ({
        fillStyle:'', imageSmoothingEnabled:false,
        fillRect(...args) { drawCalls.push(['fill', ...args]); },
        drawImage(...args) { drawCalls.push(['draw', ...args.slice(1)]); },
        getImageData(x, y, width, height) {
            assert.deepEqual([x, y, width, height], [0, 0, 3, 2]);
            return {data:new Uint8ClampedArray(3 * 2 * 4).fill(255)};
        }
    });
    image.nodes['image-file'].files = [{}];
    await image.nodes['image-file'].listeners.change();
    assert.deepEqual(drawCalls[0], ['fill', 0, 0, 3, 2]);
    assert.deepEqual(drawCalls[1], ['draw', 0, 0, 2, 2]);
    assert.match(image.nodes['image-status'].textContent, /Vorschau bereit/);
    drawCalls.length = 0;
    await image.nodes['image-form'].onsubmit({preventDefault(){}});
    assert.equal(uploadedImage.length, 3 * 2 * 3);
    assert.deepEqual(drawCalls[0], ['fill', 0, 0, 3, 2]);
    assert.deepEqual(drawCalls[1], ['draw', 0, 0, 2, 2]);
    console.log('PASS: image preview and RGB upload use the reported matrix dimensions');

    const textFile = client();
    textFile.nodes['marquee-file'].files = [{text:async () => 'Grüße\nfrom a file 42'}];
    textFile.nodes['christmas-poem-enabled'].checked = true;
    textFile.nodes['clock-enabled'].checked = true;
    await textFile.nodes['marquee-file-form'].onsubmit({preventDefault(){}});
    assert.deepEqual(JSON.parse(JSON.stringify(textFile.socket.sent.at(-1))),
        {type:'marquee_text',text:'Gruesse from a file 42'});
    assert.equal(textFile.nodes['christmas-poem-enabled'].checked, false);
    assert.equal(textFile.nodes['clock-enabled'].checked, false);
    assert.match(textFile.nodes['marquee-file-status'].textContent, /angezeigt/);
    const messagesAfterValidFile = textFile.socket.sent.length;
    textFile.nodes['marquee-file'].files = [{text:async () => 'X'.repeat(4097)}];
    await textFile.nodes['marquee-file-form'].onsubmit({preventDefault(){}});
    assert.equal(textFile.socket.sent.length, messagesAfterValidFile);
    assert.match(textFile.nodes['marquee-file-status'].textContent, /4096/);
    console.log('PASS: custom text files are sanitized and displayed as marquee text');
})().catch(error => { console.error(error); process.exitCode = 1; });
