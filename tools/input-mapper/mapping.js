export const groups = [
    {name: 'Face buttons', actions: ['Cross', 'Circle', 'Triangle', 'Square']},
    {name: 'Shoulders, triggers and stick clicks', actions: ['L1', 'R1', 'L2', 'R2', 'L3', 'R3']},
    {name: 'Directional controls', actions: ['Up', 'Right', 'Down', 'Left']},
    {name: 'Left analog stick', actions: ['LeftStickLeft', 'LeftStickRight', 'LeftStickUp', 'LeftStickDown']},
    {name: 'Right analog stick', actions: ['RightStickLeft', 'RightStickRight', 'RightStickUp', 'RightStickDown']},
    {name: 'Touch and utility', actions: ['Options', 'TouchLeft', 'TouchRight', 'StickModifier', 'Shake', 'ToggleMouse', 'ToggleFullscreen', 'ToggleBorderless', 'TogglePerformanceOverlay', 'Screenshot', 'ShowPadStatus', 'VolumeUp', 'VolumeDown', 'ToggleMute', 'ReloadInputMapping']}
];

export const actions = groups.flatMap(group => group.actions);
export const padButtons = new Set(['Cross', 'Circle', 'Triangle', 'Square', 'L1', 'R1', 'L2', 'R2', 'L3', 'R3', 'Options', 'Up', 'Right', 'Down', 'Left']);
export const mouseValues = ['Left', 'Middle', 'Right', 'X1', 'X2'];
export const wheelValues = ['Up', 'Down', 'Left', 'Right'];
export const emulatorActions = ['ToggleFullscreen', 'ToggleBorderless', 'TogglePerformanceOverlay', 'Screenshot', 'ShowPadStatus', 'VolumeUp', 'VolumeDown', 'ToggleMute', 'ReloadInputMapping'];
export const chordButtons = ['Cross', 'Circle', 'Triangle', 'Square', 'L1', 'R1', 'L2', 'R2', 'L3', 'R3', 'Options', 'Up', 'Right', 'Down', 'Left', 'TouchPad'];

export const defaults = {
    Cross: ['KEY:Return', 'KEY:Space'], Circle: ['KEY:C'], Triangle: ['KEY:I'], Square: ['MOUSE:Left'],
    L1: ['KEY:Q'], R1: ['KEY:E', 'KEY:Left Alt', 'KEY:Right Alt'], L2: ['KEY:R', 'MOUSE:X1'], R2: ['MOUSE:Right'],
    L3: ['KEY:Left Shift', 'KEY:Right Shift'], R3: ['KEY:Left Ctrl', 'KEY:Right Ctrl'], Options: ['KEY:Escape'],
    Up: ['KEY:Up', 'WHEEL:Up'], Right: ['KEY:Right'], Down: ['KEY:Down', 'WHEEL:Down'], Left: ['KEY:Left'],
    LeftStickLeft: ['KEY:A'], LeftStickRight: ['KEY:D'], LeftStickUp: ['KEY:W'], LeftStickDown: ['KEY:S'],
    RightStickLeft: ['KEY:F'], RightStickRight: ['KEY:H'], RightStickUp: ['KEY:T'], RightStickDown: ['KEY:G'],
    TouchLeft: ['KEY:Backspace'], TouchRight: ['KEY:Tab'], StickModifier: [], Shake: ['KEY:X'],
    ToggleMouse: ['KEY:F7', 'MOUSE:Middle'], ToggleFullscreen: ['KEY:F11'], ToggleBorderless: ['KEY:F2'], TogglePerformanceOverlay: ['KEY:F10'], Screenshot: ['KEY:F12'], ShowPadStatus: ['KEY:F9'], VolumeUp: ['KEY:F6'], VolumeDown: ['KEY:F5'], ToggleMute: ['KEY:F8'], ReloadInputMapping: ['KEY:F1']
};

export function actionsForInput(search, bindings) {
    let query = search.trim().toLowerCase().replace(/^(key|mouse|wheel|pad)\s*:\s*/u, '$1:');
    if (!query) return new Set();
    const turbo = query.match(/^turbo[ \t]+(key|mouse)\s*:\s*(.+)$/u);
    if (turbo) {
        const source = `${turbo[1]}:${turbo[2]}`;
        return new Set(bindings.filter(({mode, type, value}) =>
            mode === 'TURBO' && `${type}:${value}`.toLowerCase() === source).map(binding => binding.action));
    }
    if (query.startsWith('pad:')) {
        const chord = canonicalChord(query.slice(4));
        if (chord === undefined) return new Set();
        query = `pad:${chord.toLowerCase()}`;
    }
    const keyboardQuery = `key:${query}`;
    return new Set(actions.filter(action => {
        const custom = bindings.filter(binding => binding.action === action);
        const sources = custom.length
            ? custom.filter(binding => binding.value).map(({type, value}) => `${type}:${value}`)
            : defaults[action];
        return sources.some(source => {
            const input = source.toLowerCase();
            return input === query || input === keyboardQuery;
        });
    }));
}

export function inputFilename(titleId) {
    if (titleId === '') return 'anyps5-input.ini';
    if (typeof titleId !== 'string' || titleId.length > 32 || /[^A-Za-z0-9_-]/u.test(titleId)) return undefined;
    return `anyps5-input.${titleId}.ini`;
}

export function inputTitleId(filename) {
    const match = /^anyps5-input(?:\.([^.]+))?\.ini$/u.exec(filename);
    if (!match) return undefined;
    const titleId = match[1] ?? '';
    return inputFilename(titleId) === filename ? titleId : undefined;
}

export function typesForAction(action) {
    if (!actions.includes(action)) return [];
    if (emulatorActions.includes(action)) return ['KEY', 'PAD'];
    return padButtons.has(action) ? ['KEY', 'MOUSE', 'WHEEL'] : ['KEY', 'MOUSE'];
}

export function asciiTrim(value) {
    return value.replace(/^[\t\n\v\f\r ]+|[\t\n\v\f\r ]+$/gu, '');
}

export function asciiUpper(value) {
    return value.replace(/[a-z]+/gu, letters => letters.toUpperCase());
}

export function canonicalValue(value, choices) {
    if (typeof value !== 'string') return undefined;
    const wanted = asciiUpper(asciiTrim(value));
    return choices.find(choice => asciiUpper(choice) === wanted);
}

export function canonicalChord(value) {
    if (typeof value !== 'string') return undefined;
    const buttons = new Set();
    for (const part of value.split('+')) {
        const button = canonicalValue(part, chordButtons);
        if (button === undefined) return undefined;
        buttons.add(button);
    }
    return chordButtons.filter(button => buttons.has(button)).join('+');
}
