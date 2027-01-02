import {actions, asciiTrim, asciiUpper, canonicalChord, canonicalValue, chordButtons, defaults, mouseValues, padButtons, typesForAction, wheelValues} from './mapping.js';
import {keyNames} from './keys.js';

export const settings = [
    {name: 'LeftStickDeadzone', kind: 'percent', minimum: 0, maximum: 90, builtin: '0'},
    {name: 'RightStickDeadzone', kind: 'percent', minimum: 0, maximum: 90, builtin: '0'},
    {name: 'LeftStickSaturation', minimum: 50, maximum: 100, builtin: '100'},
    {name: 'RightStickSaturation', minimum: 50, maximum: 100, builtin: '100'},
    {name: 'MouseSensitivity', minimum: 0, minimumExclusive: true, maximum: 10, builtin: '1'},
    {name: 'MouseVerticalScale', minimum: 0.1, maximum: 10, builtin: '1'},
    {name: 'MouseCurve', minimum: 0.2, maximum: 5, builtin: '1'},
    {name: 'MouseDeadzoneOffset', minimum: 0, maximum: 0.9, builtin: '0.2'},
    {name: 'MouseMaxSpeed', minimum: 0.1, maximum: 10, builtin: '1'},
    {name: 'MouseSmoothingMs', minimum: 0, maximum: 500, builtin: '10'},
    {name: 'MouseDecayMs', minimum: 1, maximum: 1000, builtin: '30'},
    {name: 'StickModifierScale', minimum: 0.05, maximum: 1, builtin: '0.5'},
    {name: 'KeyboardRampMs', minimum: 0, maximum: 2000, builtin: '0'},
    {name: 'TriggerRampMs', minimum: 0, maximum: 2000, builtin: '0'},
    {name: 'TurboRateHz', kind: 'turboRate', minimum: 1, maximum: 30, builtin: '10'},
    {name: 'MouseStickTarget', kind: 'stickTarget', builtin: 'Right'},
    {name: 'ToggleActions', kind: 'padButtons'}
];

export const mouseStickTargets = ['Left', 'Right'];

const numberPattern = /^-?(\d+(\.\d*)?|\.\d+)([eE][+-]?\d+)?$/u;
export const sdlControllerButtons = [
    'a', 'b', 'x', 'y', 'back', 'guide', 'start', 'leftstick', 'rightstick', 'leftshoulder', 'rightshoulder',
    'dpup', 'dpdown', 'dpleft', 'dpright', 'misc1', 'paddle1', 'paddle2', 'paddle3', 'paddle4', 'touchpad'
];
export const controllerDestinations = [...chordButtons, 'TouchLeft', 'TouchRight', 'None'];

export const sdlControllerAxes = ['leftx', 'lefty', 'rightx', 'righty', 'lefttrigger', 'righttrigger'];
export const controllerSlots = ['P1', 'P2', 'P3', 'P4'];
const stickAxes = ['LeftStickX', 'LeftStickY', 'RightStickX', 'RightStickY'];
const stickDestinations = [...stickAxes, ...stickAxes.map(axis => `-${axis}`), 'None'];
export const axisDestinations = axis => axis.endsWith('trigger') ? controllerDestinations : stickDestinations;

function scopedRemapSource(name, sources) {
    const separator = name.indexOf(':');
    if (separator < 0) return canonicalValue(name, sources);
    const player = canonicalValue(asciiTrim(name.slice(0, separator)), controllerSlots);
    if (!player) throw new Error('Controller slot must be P1, P2, P3 or P4.');
    const source = canonicalValue(asciiTrim(name.slice(separator + 1)), sources);
    return source && `${player}:${source}`;
}

function parseControllerRemap(button, value, used) {
    const name = typeof button === 'string' ? asciiTrim(button) : '';
    const source = scopedRemapSource(name, sdlControllerButtons);
    if (!source) throw new Error(`Unknown SDL controller button '${name}'.`);
    if (used.has(source)) throw new Error(`SDLButton:${source} is set more than once.`);
    const destination = canonicalValue(value, controllerDestinations);
    if (!destination) throw new Error(`SDLButton:${source}: expected a PlayStation button or None.`);
    used.add(source);
    return {button: source, destination};
}

function parseAxisRemap(axis, value, used) {
    const name = typeof axis === 'string' ? asciiTrim(axis) : '';
    const source = scopedRemapSource(name, sdlControllerAxes);
    if (!source) throw new Error(`Unknown SDL controller axis '${name}'.`);
    if (used.has(source)) throw new Error(`SDLAxis:${source} is set more than once.`);
    const destinations = axisDestinations(source);
    const destination = canonicalValue(value, destinations);
    if (!destination) throw new Error(`SDLAxis:${source}: expected a ${destinations === stickDestinations ? 'stick axis' : 'PlayStation button'} or None.`);
    used.add(source);
    return {axis: source, destination};
}

export function settingValue(setting, value) {
    const text = typeof value === 'string' ? asciiTrim(value) : '';
    if (setting.kind === 'percent') {
        if (!/^-?\d+$/u.test(text) || Number(text) < 0 || Number(text) > 90) return `${setting.name} must be a whole percentage from 0 to 90.`;
        return '';
    }
    if (setting.kind === 'turboRate') {
        if (!/^\d+$/u.test(text) || Number(text) < 1 || Number(text) > 30) return `${setting.name} must be a whole number from 1 to 30.`;
        return '';
    }
    const parsed = numberPattern.test(text) ? Number(text) : undefined;
    if (setting.minimumExclusive) {
        if (!Number.isFinite(parsed) || parsed <= setting.minimum || parsed > setting.maximum) return `${setting.name} must be a number greater than ${setting.minimum} and at most ${setting.maximum}.`;
        return '';
    }
    if (setting.kind === 'stickTarget') {
        if (canonicalValue(text, mouseStickTargets) === undefined) return `${setting.name} must be LEFT or RIGHT.`;
        return '';
    }
    if (setting.kind === 'padButtons') {
        for (const part of text.split(',')) {
            const name = asciiTrim(part);
            if (!name) return `${setting.name} has an empty action name.`;
            const action = canonicalValue(name, actions);
            if (action === undefined) return `${setting.name}: unknown action '${name}'.`;
            if (!padButtons.has(action)) return `${setting.name} only lists pad buttons, not '${action}'.`;
        }
        return '';
    }
    const underflows = parsed === 0 && /[1-9]/u.test(text.split(/e/iu, 1)[0]);
    if (parsed === undefined || !Number.isFinite(parsed) || underflows || parsed < setting.minimum || parsed > setting.maximum) {
        return `${setting.name} must be a number from ${setting.minimum} to ${setting.maximum}.`;
    }
    return '';
}

export function findSetting(name) {
    const canonical = canonicalValue(name, settings.map(setting => setting.name));
    return canonical === undefined ? undefined : settings.find(setting => setting.name === canonical);
}

export function validateSettings(configuration) {
    const errors = [];
    const accepted = [];
    const seen = new Set();
    if (!Array.isArray(configuration)) return {errors: [{index: 0, message: 'Settings must be a list of names and values.'}], settings: accepted};
    for (const [index, item] of configuration.entries()) {
        const setting = findSetting(item?.name);
        if (setting === undefined) {
            errors.push({index, message: `${item?.name ?? 'Setting'}: unknown input setting.`});
            continue;
        }
        const failure = settingValue(setting, item?.value);
        if (seen.has(setting.name)) {
            errors.push({index, message: `${setting.name} is set more than once.`});
        } else if (failure) {
            errors.push({index, message: failure});
        } else {
            seen.add(setting.name);
            accepted.push({name: setting.name, value: asciiTrim(item.value)});
        }
    }
    return {errors, settings: accepted};
}

export function splitMode(source) {
    const text = asciiTrim(source);
    const space = text.search(/[ \t]/u);
    if (space === -1 || asciiUpper(text.slice(0, space)) !== 'TURBO') return {rest: text};
    return {mode: 'TURBO', rest: asciiTrim(text.slice(space + 1))};
}

function padChordConflicts(sources) {
    const chords = new Map();
    for (const [source, owners] of sources) {
        if (!source.startsWith('PAD:')) continue;
        let mask = 0;
        for (const button of source.slice(4).split('+')) mask |= 1 << chordButtons.indexOf(button);
        chords.set(mask, {source, owners});
    }
    if (chords.size < 2) return;
    for (const [mask, {source, owners}] of chords) {
        const actions = new Map(owners.map(owner => [owner.action, owner]));
        for (let subset = (mask - 1) & mask; subset; subset = (subset - 1) & mask) {
            const shorter = chords.get(subset);
            if (!shorter) continue;
            for (const owner of shorter.owners) {
                if (!actions.has(owner.action)) actions.set(owner.action, owner);
            }
        }
        sources.set(source, [...actions.values()]);
    }
}

export function validate(entries) {
    const errors = [];
    const warnings = [];
    const bindings = [];
    const seen = new Set();
    if (!Array.isArray(entries)) return {errors: [{message: 'Configuration must be a list of bindings.'}], warnings, bindings};
    entries.forEach((entry, index) => {
        const action = canonicalValue(entry?.action, actions);
        const type = canonicalValue(entry?.type, ['KEY', 'MOUSE', 'WHEEL', 'PAD']);
        let message;
        if (!action) message = 'Unknown or empty action.';
        else if (!type) message = 'Input type must be KEY, MOUSE, WHEEL or PAD.';
        else if (!typesForAction(action).includes(type)) message = `${action} cannot use ${type}.`;
        const choices = type === 'KEY' ? keyNames : type === 'MOUSE' ? mouseValues : wheelValues;
        const value = type === 'PAD' ? canonicalChord(entry?.value) : canonicalValue(entry?.value, choices);
        if (!message && !value) message = `Unknown or empty ${type} value.`;
        if (!message && /[#;\r\n]/u.test(value)) message = 'This SDL key name cannot be represented in the current INI comment syntax.';
        if (!message && entry?.mode !== undefined && entry.mode !== 'TURBO') message = 'Mode must be TURBO.';
        if (!message && entry?.mode && !padButtons.has(action)) message = 'Turbo can only be used on a pad button.';
        if (!message && entry?.mode && type === 'WHEEL') message = 'Turbo cannot use the mouse wheel.';
        if (message) {
            errors.push({index, message: `${entry?.action || 'Binding'}: ${message}`});
            return;
        }
        const binding = entry?.mode ? {action, type, value, mode: entry.mode} : {action, type, value};
        const identity = `${entry?.mode ? `${entry.mode}:` : ''}${action}:${type}:${value}`;
        if (seen.has(identity)) warnings.push({index, message: `${action}: duplicate ${type}:${value} will be omitted.`});
        else bindings.push(binding);
        seen.add(identity);
    });
    const configured = new Set(bindings.map(binding => binding.action));
    const sources = new Map();
    const effective = bindings.map(binding => ({action: binding.action, source: `${binding.type}:${binding.value}`, builtin: false}));
    for (const action of actions) {
        if (!configured.has(action)) {
            for (const source of defaults[action]) effective.push({action, source, builtin: true});
        }
    }
    for (const binding of effective) {
        const owners = sources.get(binding.source) || [];
        if (!owners.some(owner => owner.action === binding.action)) owners.push(binding);
        sources.set(binding.source, owners);
    }
    padChordConflicts(sources);
    for (const [source, owners] of sources) {
        if (owners.length > 1 && owners.some(owner => !owner.builtin)) {
            warnings.push({message: `${source} controls ${owners.map(owner => `${owner.action}${owner.builtin ? ' (built-in)' : ''}`).join(' and ')}.`});
        }
    }
    return {errors, warnings, bindings};
}

export function serialize(entries, configuration = [], controllerRemaps = [], axisRemaps = []) {
    const result = validate(entries);
    if (result.errors.length) throw new Error(result.errors.map(error => error.message).join('\n'));
    const checked = validateSettings(configuration);
    if (checked.errors.length) throw new Error(checked.errors.map(error => error.message).join('\n'));
    if (!Array.isArray(controllerRemaps)) throw new TypeError('Controller remaps must be a list.');
    if (!Array.isArray(axisRemaps)) throw new TypeError('Controller remaps must be a list.');
    const lines = [];
    for (const action of actions) {
        for (const binding of result.bindings.filter(binding => binding.action === action)) {
            lines.push(`${action} = ${binding.mode ? `${binding.mode} ` : ''}${binding.type}:${binding.value}`);
        }
    }
    for (const setting of settings) {
        const found = checked.settings.find(item => item.name === setting.name);
        if (found) lines.push(`${found.name} = ${found.value.replace(/[\r\n]+/gu, ' ')}`);
    }
    const used = new Set();
    for (const remap of controllerRemaps) {
        const {button, destination} = parseControllerRemap(remap?.button, remap?.destination, used);
        lines.push(`SDLButton:${button} = ${destination}`);
    }
    const usedAxes = new Set();
    for (const remap of axisRemaps) {
        const {axis, destination} = parseAxisRemap(remap?.axis, remap?.destination, usedAxes);
        lines.push(`SDLAxis:${axis} = ${destination}`);
    }
    return lines.length ? `${lines.join('\n')}\n` : '';
}

export function parseIni(text) {
    if (typeof text !== 'string') throw new TypeError('INI content must be text.');
    const entries = [];
    const configuration = [];
    const controllerRemaps = [];
    const controllerButtons = new Set();
    const axisRemaps = [];
    const controllerAxes = new Set();
    const errors = [];
    const warnings = [];
    const identities = new Set();
    text.replace(/^\uFEFF/u, '').split('\n').forEach((line, index) => {
        const content = asciiTrim(line.split(/[#;]/u, 1)[0]);
        if (!content) return;
        const separator = content.indexOf('=');
        const source = content.slice(separator + 1);
        const name = content.slice(0, separator);
        const nameColon = name.indexOf(':');
        if (separator !== -1 && nameColon !== -1 && asciiUpper(asciiTrim(name.slice(0, nameColon))) === 'SDLBUTTON') {
            try {
                controllerRemaps.push(parseControllerRemap(name.slice(nameColon + 1), source, controllerButtons));
            } catch (error) {
                errors.push({line: index + 1, message: error.message});
            }
            return;
        }
        if (separator !== -1 && nameColon !== -1 && asciiUpper(asciiTrim(name.slice(0, nameColon))) === 'SDLAXIS') {
            try {
                axisRemaps.push(parseAxisRemap(name.slice(nameColon + 1), source, controllerAxes));
            } catch (error) {
                errors.push({line: index + 1, message: error.message});
            }
            return;
        }
        const setting = findSetting(name);
        if (separator !== -1 && setting !== undefined) {
            if (configuration.some(item => item.name === setting.name)) {
                errors.push({line: index + 1, message: `${setting.name} is set more than once.`});
            } else {
                const failure = settingValue(setting, source);
                if (failure) errors.push({line: index + 1, message: failure});
                else configuration.push({name: setting.name, value: asciiTrim(source)});
            }
            return;
        }
        const {mode, rest} = splitMode(source);
        const colon = rest.indexOf(':');
        if (separator === -1 || colon === -1) {
            errors.push({line: index + 1, message: 'Expected Action = TYPE:VALUE.'});
            return;
        }
        const entry = {action: asciiTrim(name), type: rest.slice(0, colon), value: rest.slice(colon + 1), ...(mode ? {mode} : {})};
        const result = validate([entry]);
        if (result.errors.length) {
            errors.push(...result.errors.map(error => ({line: index + 1, message: error.message})));
            return;
        }
        const binding = result.bindings[0];
        const identity = JSON.stringify(binding);
        if (identities.has(identity)) warnings.push({line: index + 1, message: 'Duplicate binding ignored.'});
        else entries.push(binding);
        identities.add(identity);
    });
    return {entries, settings: configuration, controllerRemaps, axisRemaps, errors, warnings};
}
