import test from 'node:test';
import assert from 'node:assert/strict';

import {
    controllerDestinations, findSetting, mouseStickTargets, parseIni, sdlControllerButtons,
    serialize, settingValue, settings, validate, validateSettings
} from '../validation.js';

const setting = name => settings.find(item => item.name === name);

test('shared inputs list each action once across held and Turbo bindings', () => {
    for (const [source, extra] of [['KEY:V', ''], ['MOUSE:X1', ' and L2 (built-in)']]) {
        const text = `Cross = ${source}\nCross = TURBO ${source}\nCircle = ${source}\n`;
        const {entries} = parseIni(text);
        assert.equal(serialize(entries), text);
        assert.deepEqual(validate(entries).warnings, [{message: `${source} controls Cross and Circle${extra}.`}]);
    }
    const {entries} = parseIni('Cross = KEY:V\nCross = TURBO KEY:V\n');
    assert.deepEqual(validate(entries).warnings, []);
});

test('validation shares its destination and controller button catalogues', () => {
    assert.deepEqual(mouseStickTargets, ['Left', 'Right']);
    assert.equal(sdlControllerButtons.length, 21);
    assert.equal(new Set(sdlControllerButtons).size, sdlControllerButtons.length);
    assert.ok(sdlControllerButtons.every(button => button === button.toLowerCase()));
    assert.equal(controllerDestinations.at(-1), 'None');
    assert.ok(controllerDestinations.includes('Cross'));
    assert.ok(controllerDestinations.includes('TouchPad'));
    assert.equal(new Set(settings.map(item => item.name)).size, settings.length);
    assert.deepEqual(settings.filter(item => item.builtin === undefined).map(item => item.name), ['ToggleActions']);
});

test('percent settings accept whole values across the inclusive range', () => {
    assert.equal(settingValue(setting('LeftStickDeadzone'), '0'), '');
    assert.equal(settingValue(setting('LeftStickDeadzone'), '90'), '');
    assert.equal(settingValue(setting('LeftStickDeadzone'), '-0'), '');
    assert.equal(settingValue(setting('RightStickDeadzone'), ' 45 '), '');
    for (const value of ['90.0', '1e1', '-1', '91', '45.5']) {
        assert.equal(settingValue(setting('LeftStickDeadzone'), value), 'LeftStickDeadzone must be a whole percentage from 0 to 90.');
    }
});

test('an exclusive minimum rejects its bound and non-finite numbers', () => {
    const message = 'MouseSensitivity must be a number greater than 0 and at most 10.';
    assert.equal(settingValue(setting('MouseSensitivity'), '0.0001'), '');
    assert.equal(settingValue(setting('MouseSensitivity'), '10'), '');
    for (const value of ['0', '10.0001', '1e309', 'Infinity', 'nan', '']) {
        assert.equal(settingValue(setting('MouseSensitivity'), value), message);
    }
});

test('stick saturation accepts and preserves decimal percentages in both settings', () => {
    for (const name of ['LeftStickSaturation', 'RightStickSaturation']) {
        assert.equal(findSetting(name.toLowerCase()), setting(name));
        assert.ok(setting(name));
        assert.equal(setting(name).builtin, '100');
        for (const value of ['50', '80.5', '100']) {
            assert.equal(settingValue(setting(name), value), '');
        }
        for (const value of ['49.9', '100.1', 'Infinity']) {
            assert.equal(settingValue(setting(name), value), `${name} must be a number from 50 to 100.`);
        }
    }
});

test('an inclusive minimum accepts its bound and rejects values below it', () => {
    assert.equal(settingValue(setting('MouseVerticalScale'), '0.1'), '');
    assert.equal(settingValue(setting('MouseVerticalScale'), '10'), '');
    assert.equal(settingValue(setting('MouseVerticalScale'), '0.0999'), 'MouseVerticalScale must be a number from 0.1 to 10.');
    assert.equal(settingValue(setting('MouseVerticalScale'), '10.0001'), 'MouseVerticalScale must be a number from 0.1 to 10.');
});

test('the stick target and pad button lists report their own failures', () => {
    assert.equal(settingValue(setting('MouseStickTarget'), 'left'), '');
    assert.equal(settingValue(setting('MouseStickTarget'), 'Both'), 'MouseStickTarget must be LEFT or RIGHT.');
    assert.equal(settingValue(setting('ToggleActions'), 'cross, R2'), '');
    assert.equal(settingValue(setting('ToggleActions'), 'R2,,L1'), 'ToggleActions has an empty action name.');
    assert.equal(settingValue(setting('ToggleActions'), "ToggleBorderless"), "ToggleActions only lists pad buttons, not 'ToggleBorderless'.");
    assert.equal(settingValue(setting('ToggleActions'), 'Nope'), "ToggleActions: unknown action 'Nope'.");
});

test('ToggleActions exports validated lists on one INI line', () => {
    for (const value of ['R2,\nL1', 'R2,\r\nL1']) {
        const configuration = [{name: 'ToggleActions', value}];
        assert.deepEqual(validateSettings(configuration).errors, []);
        const output = serialize([], configuration);
        assert.equal(output, 'ToggleActions = R2, L1\n');
        const imported = parseIni(output);
        assert.deepEqual(imported.errors, []);
        assert.deepEqual(imported.settings, [{name: 'ToggleActions', value: 'R2, L1'}]);
    }
    assert.throws(() => serialize([], [{name: 'ToggleActions', value: 'R2,\n,L1'}]), /empty action name/u);
    assert.deepEqual(parseIni('ToggleActions = R2,\nL1\n').errors.map(error => error.line), [1, 2]);
});

test('a carriage return in an imported ToggleActions list cannot split the preview', () => {
    const imported = parseIni('ToggleActions = R2,\rL1\r\n');
    assert.deepEqual(imported.errors, []);
    assert.equal(serialize(imported.entries, imported.settings), 'ToggleActions = R2, L1\n');
});

test('findSetting folds names in ASCII and trims surrounding spaces', () => {
    assert.equal(findSetting(' mousesensitivity '), setting('MouseSensitivity'));
    assert.equal(findSetting('MOUSESTICKTARGET'), setting('MouseStickTarget'));
    assert.equal(findSetting('nope'), undefined);
});

test('validateSettings names unknown and repeated settings by index', () => {
    assert.deepEqual(validateSettings(null), {errors: [{index: 0, message: 'Settings must be a list of names and values.'}], settings: []});
    assert.deepEqual(validateSettings([{name: 'Nope', value: '1'}]), {errors: [{index: 0, message: 'Nope: unknown input setting.'}], settings: []});
    const repeated = validateSettings([{name: 'MouseVerticalScale', value: '2'}, {name: 'MouseVerticalScale', value: '3'}]);
    assert.deepEqual(repeated.errors, [{index: 1, message: 'MouseVerticalScale is set more than once.'}]);
    assert.deepEqual(repeated.settings, [{name: 'MouseVerticalScale', value: '2'}]);
});

test('validate warns about a duplicate binding instead of keeping both', () => {
    assert.deepEqual(validate('not a list'), {errors: [{message: 'Configuration must be a list of bindings.'}], warnings: [], bindings: []});
    const duplicate = validate([{action: 'Cross', type: 'KEY', value: 'J'}, {action: 'Cross', type: 'KEY', value: 'j'}]);
    assert.deepEqual(duplicate.errors, []);
    assert.deepEqual(duplicate.warnings, [{index: 1, message: 'Cross: duplicate KEY:J will be omitted.'}]);
    assert.deepEqual(duplicate.bindings, [{action: 'Cross', type: 'KEY', value: 'J'}]);
    assert.deepEqual(validate([{action: 'Cross', type: 'NOPE', value: 'J'}]).errors, [{index: 0, message: 'Cross: Input type must be KEY, MOUSE, WHEEL or PAD.'}]);
});

test('serialize and parseIni reject the wrong container types', () => {
    assert.equal(serialize([]), '');
    assert.throws(() => serialize([], [], 'nope'), {name: 'TypeError', message: 'Controller remaps must be a list.'});
    assert.throws(() => serialize([], [{name: 'MouseSensitivity', value: '0'}]), /MouseSensitivity must be a number greater than 0/u);
    assert.throws(() => parseIni(5), {name: 'TypeError', message: 'INI content must be text.'});
    assert.deepEqual(parseIni(''), {entries: [], settings: [], controllerRemaps: [], axisRemaps: [], errors: [], warnings: []});
});
