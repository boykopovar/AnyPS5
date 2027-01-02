import test from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {diagnostic, initialLocale, locales, messages, translate} from '../i18n.js';
import {captureKey} from '../capture.js';
import {parseIni, serialize, validate, validateSettings} from '../validation.js';

test('every selectable language supplies the primary interface and English fallbacks are complete', () => {
    assert.equal(locales[0].code, 'ar-EG');
    assert.equal(new Set(locales.map(item => item.code)).size, locales.length);
    const required = ['controls', 'configuration', 'help', 'settings', 'language', 'close', 'intro', 'search', 'import', 'reset', 'select', 'add', 'capture', 'remove', 'download', 'copy', 'backControls', 'helpIntro', 'configIntro', 'controllerButtons', 'noOverride', 'inputSettings', 'inputSettingsHelp', 'inheritSetting'];
    required.push('replaceTitle', 'replaceHelp', 'keepEditing', 'discard', 'draftTitle', 'draftHelp', 'restoreDraft', 'draftRestored');
    required.push('profileTitleId', 'profileTitleIdHelp', 'profileTitleIdError');
    required.push('importRejected', 'importRead', 'line', 'preserved', 'imported', 'importFailed', 'fileTooLarge', 'invalidUtf8');
    required.push('downloaded', 'copied', 'clipboardFailed');
    for (let index = 0; index < 6; index++) required.push(`group${index}`);
    for (let index = 0; index < 4; index++) required.push(`faq${index}Question`, `faq${index}Answer`);
    for (const [key, message] of Object.entries(messages.en)) {
        assert.equal(typeof message, 'string', `en: ${key}`);
        assert.notEqual(message.trim(), '', `en: ${key}`);
    }
    for (const locale of locales) {
        assert.doesNotThrow(() => new Intl.DateTimeFormat(locale.code));
        assert.equal(locale.direction, ['ar-EG', 'ur', 'fa'].includes(locale.code) ? 'rtl' : 'ltr');
        assert.ok(messages[locale.code], locale.code);
        for (const key of required) {
            assert.equal(typeof messages[locale.code][key], 'string', `${locale.code}: ${key}`);
            assert.notEqual(messages[locale.code][key].trim(), '', `${locale.code}: ${key}`);
        }
    }
});

test('first visits use English while valid saved language preferences are retained', () => {
    for (const saved of [undefined, null, '', 'unsupported']) assert.equal(initialLocale(saved), 'en');
    for (const locale of locales) assert.equal(initialLocale(locale.code), locale.code);
});

test('every language translates the controller scope and the key capture controls', () => {
    const keys = ['controllerRemapScope', 'allControllers', 'skip', 'mainNav', 'groups', 'find', 'clock', 'output', 'captureHelp', 'captureCancelled', 'captureBlur', 'captured', 'resetDone', 'noDefault', 'bindingLabel', 'typeLabel', 'valueLabel', 'addLabel', 'captureLabel', 'removeLabel'];
    const placeholders = text => (text.match(/\{\w+\}/gu) ?? []).sort();
    for (const {code} of locales) {
        for (const key of keys) {
            const text = messages[code][key];
            assert.ok(text?.trim(), `${code}: ${key}`);
            if (code !== 'en') assert.notEqual(text, messages.en[key], `${code}: ${key}`);
            assert.deepEqual(placeholders(text), placeholders(messages.en[key]), `${code}: ${key}`);
        }
        assert.notEqual(messages[code].controllerRemapScope, messages[code].allControllers, code);
    }
});

test('language substitution preserves canonical inputs and exported INI bytes', () => {
    const source = 'Cross = KEY:F\nCross = KEY:Space\nToggleMouse = MOUSE:X1\n';
    const entries = parseIni(source).entries;
    for (const locale of locales) {
        assert.ok(translate(locale.code, 'builtin', {inputs: 'KEY:F, KEY:Space'}).includes('KEY:F, KEY:Space'));
        assert.equal(serialize(entries), source);
    }
    assert.equal(translate('ar-EG', 'captured', {value: 'F', action: 'Cross'}), 'تم تسجيل F لـ Cross.');
    assert.equal(translate('unsupported', 'help'), 'Help');
});

test('translated diagnostics retain action tokens and unknown technical details', () => {
    assert.equal(diagnostic('ar-EG', 'Cross: Unknown or empty KEY value.'), 'Cross: قيمة KEY مش معروفة أو فاضية.');
    assert.equal(diagnostic('sv', 'Cross: Unknown or empty KEY value.'), 'Cross: Okänt eller tomt KEY-värde.');
    assert.equal(diagnostic('ar-EG', 'Unexpected diagnostic'), 'Unexpected diagnostic');
    assert.equal(diagnostic('sv', 'Unexpected diagnostic'), 'Unexpected diagnostic');
    assert.equal(diagnostic('ar-EG', 'Composition and dead keys are ambiguous. Select an SDL key from the list.'), 'زرار تركيب الحروف مش واضح في التسجيل. اختار زرار SDL من القائمة.');
    assert.equal(diagnostic('fr', 'Cross: Unknown or empty KEY value.'), 'Cross : Valeur KEY inconnue ou vide.');
});

test('translated controller diagnostics preserve button names and None', () => {
    assert.equal(diagnostic('sv', "Unknown SDL controller button 'leftx'."), "Okänd SDL-handkontrollknapp 'leftx'.");
    assert.equal(diagnostic('sv', 'SDLButton:a is set more than once.'), 'SDLButton:a anges mer än en gång.');
    assert.equal(diagnostic('pt-BR', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a: O valor deve ser um botão do PlayStation ou None.');
    assert.equal(diagnostic('ar-EG', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a: القيمة لازم تكون زرار PlayStation أو None.');
});

const controllerLocales = ['ar-EG', 'de', 'es', 'fr', 'pt-BR', 'sv', 'tr', 'zh-Hans'];

test('setting diagnostics keep the rejected name and action verbatim', () => {
    const name = 'LeftStickDeadzone and RightStickDeadzone';
    const [setting] = validateSettings([{name, value: '10'}]).errors;
    const [action] = parseIni('ToggleActions = Cross and Circle').errors;
    assert.equal(diagnostic('sv', setting.message), `${name}: okänd inmatningsinställning.`);
    for (const {code} of locales) {
        assert.ok(diagnostic(code, action.message).includes('Cross and Circle'), code);
        assert.ok(diagnostic(code, setting.message).includes(name), code);
    }
});

test('right-to-left diagnostics isolate rejected INI names including signs and punctuation', () => {
    const {errors} = parseIni('ToggleActions = -1\nSDLButton:left_ = Cross\n-Circle = KEY:A');
    const names = ['-1', 'left_', '-Circle'];
    assert.equal(errors.length, names.length);
    for (const {code, direction} of locales) {
        for (const [index, {message}] of errors.entries()) {
            const text = diagnostic(code, message);
            const name = names[index];
            assert.ok(text.includes(name), code);
            assert.equal(text.includes(`\u2066${name}\u2069`), direction === 'rtl', code);
        }
    }
});

test('rejected inputs keep words that also occur in translated messages', () => {
    const [button, toggle, action] = parseIni([
        'SDLButton:left controls right (built-in) = None',
        'ToggleActions = INI content must be text.',
        'Unknown or empty action. = KEY:A'
    ].join('\n')).errors;
    for (const code of controllerLocales) {
        assert.ok(diagnostic(code, button.message).includes('left controls right (built-in)'), code);
        assert.ok(diagnostic(code, toggle.message).includes('INI content must be text.'), code);
        assert.match(diagnostic(code, action.message), /^\u2066?Unknown or empty action\./u, code);
    }
});

test('every language translates a setting range error', () => {
    const message = 'MouseSensitivity must be a number greater than 0 and at most 10.';
    for (const {code} of locales) {
        const translated = diagnostic(code, message);
        if (code === 'en') assert.equal(translated, message);
        else assert.notEqual(translated, message, code);
        assert.ok(translated.includes('MouseSensitivity'), code);
        assert.ok(translated.includes('10'), code);
    }
});

test('every language keeps the input name whole in a repeated remap error', () => {
    for (const {code} of locales) {
        assert.ok(diagnostic(code, 'SDLButton:a is set more than once.').includes('SDLButton:a'), code);
    }
});

test('setting errors translate the complete range or keep the English fallback', () => {
    const [sensitivity] = parseIni('MouseSensitivity = 0').errors;
    assert.equal(diagnostic('sv', sensitivity.message), 'MouseSensitivity måste vara ett tal större än 0 och högst 10.');
    const [settings] = validateSettings(null).errors;
    for (const code of ['ar-EG', 'pt-BR', 'sv']) assert.equal(diagnostic(code, settings.message), settings.message);
});

test('Swedish setting errors distinguish whole percentages, numeric ranges and duplicate settings', () => {
    const {errors} = parseIni([
        'LeftStickDeadzone = 80.5', 'RightStickSaturation = 80.5', 'rightsticksaturation = 90',
        'LeftStickSaturation = 49.9', 'StickModifierScale = 0.04'
    ].join('\n'));
    assert.deepEqual(errors.map(({line, message}) => translate('sv', 'line', {line, message: diagnostic('sv', message)})), [
        'Rad 1: LeftStickDeadzone måste anges i hela procent från 0 till 90.',
        'Rad 3: RightStickSaturation anges mer än en gång.',
        'Rad 4: LeftStickSaturation måste vara ett tal från 50 till 100.',
        'Rad 5: StickModifierScale måste vara ett tal från 0.05 till 1.'
    ]);
});

test('stick target errors keep both accepted INI values', () => {
    const [error] = parseIni('MouseStickTarget = MIDDLE').errors;
    for (const code of controllerLocales) {
        const message = diagnostic(code, error.message);
        assert.notEqual(message, error.message, code);
        assert.match(message, /MouseStickTarget.*LEFT.*RIGHT/u, code);
    }
});

test('Swedish and Egyptian Arabic explain each ToggleActions error and keep the rejected action', () => {
    const {errors} = parseIni('ToggleActions = Cross,,Circle\nToggleActions = Cross and Circle\nToggleActions = ToggleMouse');
    assert.deepEqual(errors.map(({message}) => diagnostic('sv', message)), [
        'ToggleActions innehåller ett tomt åtgärdsnamn.',
        "ToggleActions: okänd åtgärd 'Cross and Circle'.",
        "ToggleActions får bara innehålla knappar på handkontrollen, inte 'ToggleMouse'."
    ]);
    assert.deepEqual(errors.map(({message}) => diagnostic('ar-EG', message)), [
        'ToggleActions فيه اسم حركة فاضي.',
        "ToggleActions: الحركة '\u2066Cross and Circle\u2069' مش معروفة.",
        "ToggleActions بيقبل أزرار دراع التحكم بس، مش 'ToggleMouse'."
    ]);
});

test('shared input warnings translate all owners and mark built-in bindings', () => {
    const {entries} = parseIni('Cross = KEY:F\nSquare = KEY:F');
    const [warning] = validate(entries).warnings;
    assert.equal(diagnostic('sv', warning.message), 'KEY:F styr Cross och Square och RightStickLeft (inbyggd).');
    for (const code of controllerLocales) {
        const text = diagnostic(code, warning.message);
        assert.match(text, /^\u2066?KEY:F\u2069? .*Cross .*Square .*RightStickLeft/u, code);
        assert.doesNotMatch(text, / controls | and |\(built-in\)/u, code);
    }
});

test('shared key warnings keep the bracket with its KEY prefix in right-to-left text', () => {
    const {entries} = parseIni('Cross = KEY:[\nCircle = KEY:[');
    const [warning] = validate(entries).warnings;
    for (const {code, direction} of locales) {
        const prefix = direction === 'rtl' ? '\u2066KEY:[\u2069 ' : 'KEY:[ ';
        assert.ok(diagnostic(code, warning.message).startsWith(prefix), code);
    }
});

test('duplicate bindings keep the complete input token together in right-to-left warnings', () => {
    const {entries} = parseIni('Cross = KEY:[\nCircle = KEY:Keypad +/-\nToggleFullscreen = PAD:L1+R1');
    const {warnings} = validate([...entries, ...entries]);
    for (const [index, source] of ['KEY:[', 'KEY:Keypad +/-', 'PAD:L1+R1'].entries()) {
        const {message} = warnings[index];
        assert.match(message, /: duplicate /u);
        for (const {code, direction} of locales) {
            const text = diagnostic(code, message);
            assert.ok(text.includes(source), code);
            assert.equal(text.includes('\u2066' + source + '\u2069'), direction === 'rtl', code);
        }
    }
});

test('invalid controller slots list all four players in each translated diagnostic', () => {
    const {errors} = parseIni('SDLButton:P5:a = Cross\nSDLAxis:P0:leftx = None');
    assert.equal(errors.length, 2);
    for (const {message} of errors) {
        assert.equal(diagnostic('en', message), 'Controller slot must be P1, P2, P3 or P4.');
        assert.equal(diagnostic('unsupported', message), message);
        for (const code of controllerLocales) {
            const translated = diagnostic(code, message);
            assert.doesNotMatch(translated, /Controller slot|must be| or /u, code);
            assert.deepEqual(translated.match(/P\d/gu), ['P1', 'P2', 'P3', 'P4'], code);
        }
    }
    assert.equal(diagnostic('de', errors[0].message), 'Der Controller-Slot muss P1, P2, P3 oder P4 sein.');
    assert.equal(diagnostic('es', errors[1].message), 'El número de jugador del mando debe ser P1, P2, P3 o P4.');
});

test('duplicate remaps keep the player and source in translated diagnostics', () => {
    const {errors} = parseIni('SDLButton:P1:a = Cross\nSDLButton:p1:A = Circle\nSDLAxis:P4:righty = None\nSDLAxis:P4:righty = LeftStickX');
    assert.equal(errors.length, 2);
    assert.equal(diagnostic('sv', errors[0].message), 'SDLButton:P1:a anges mer än en gång.');
    assert.equal(diagnostic('sv', errors[1].message), 'SDLAxis:P4:righty anges mer än en gång.');
});

test('scoped remap diagnostics preserve the destination type, None and the INI line', () => {
    const {errors} = parseIni('SDLButton:P3:paddle1 = LeftStickX\nSDLAxis:P2:leftx = Cross\nSDLAxis:P4:lefttrigger = RightStickX');
    assert.deepEqual(errors.map(({line, message}) => translate('zh-Hans', 'line', {line, message: diagnostic('zh-Hans', message)})), [
        '第 1 行：SDLButton:P3:paddle1 的值必须是 PlayStation 按键名或 None。',
        '第 2 行：SDLAxis:P2:leftx 的值必须是摇杆轴名或 None。',
        '第 3 行：SDLAxis:P4:lefttrigger 的值必须是 PlayStation 按键名或 None。'
    ]);
});

test('unknown per-player controller sources are quoted verbatim in translated diagnostics', () => {
    const {errors} = parseIni('SDLButton:P3:left and right = None\nSDLAxis:P1:up and down = None');
    assert.equal(errors.length, 2);
    for (const code of controllerLocales) {
        const button = diagnostic(code, errors[0].message);
        const axis = diagnostic(code, errors[1].message);
        assert.match(button, /P3:left and right/u, code);
        assert.match(axis, /P1:up and down/u, code);
        assert.doesNotMatch(button, /Unknown SDL controller/u, code);
        assert.doesNotMatch(axis, /Unknown SDL controller/u, code);
    }
});

test('Simplified Chinese labels and status messages identify the binding, filename and line', () => {
    const binding = translate('zh-Hans', 'bindingLabel', {action: 'Cross', number: 2});
    assert.equal(translate('zh-Hans', 'captureLabel', {binding}), 'Cross 的第 2 个绑定：录入按键');
    assert.equal(translate('zh-Hans', 'captured', {value: 'Return', action: 'Cross'}), '已为 Cross 录入 Return。');
    assert.equal(translate('zh-Hans', 'imported', {name: 'anyps5-input.PPSA01234.ini'}), '已导入 anyps5-input.PPSA01234.ini。');
    const {errors} = parseIni('MouseStickTarget = Right\nMouseSensitivity = 0\n');
    const {line, message} = errors[0];
    assert.equal(translate('zh-Hans', 'line', {line, message: diagnostic('zh-Hans', message)}),
        '第 2 行：MouseSensitivity 必须大于 0 且不超过 10。');
});

test('Simplified Chinese diagnostics preserve INI tokens and input names', () => {
    assert.equal(diagnostic('zh-Hans', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a 的值必须是 PlayStation 按键名或 None。');
    assert.equal(diagnostic('zh-Hans', 'KEY:Keypad : controls Triangle and L1 (built-in).'), 'KEY:Keypad : 同时控制 Triangle 和 L1（默认）。');
    assert.equal(diagnostic('zh-Hans', "Unknown SDL controller button 'left and right'."), '无法识别 SDL 手柄按键“left and right”。');
    assert.equal(diagnostic('zh-Hans', "Unknown SDL controller button 'INI content must be text.'."),
        '无法识别 SDL 手柄按键“INI content must be text.”。');
    assert.equal(diagnostic('zh-Hans', captureKey({key: 'Dead', code: 'BracketRight'}).error),
        '无法准确识别输入法组字时的按键或死键。请从列表中选择 SDL 按键。');
    assert.equal(diagnostic('zh-Hans', 'Unexpected diagnostic'), 'Unexpected diagnostic');
});

test('capture diagnostics are fully translated', () => {
    const message = captureKey({key: 'Dead', code: 'BracketRight'}).error;
    assert.equal(diagnostic('sv', message), 'Döda tangenter och kombinationstangenter är tvetydiga. Välj en SDL-tangent i listan.');
    assert.equal(diagnostic('ar-EG', message), 'زرار تركيب الحروف مش واضح في التسجيل. اختار زرار SDL من القائمة.');
});

test('Egyptian diagnostics translate setting refusals with their names and ranges', () => {
    assert.equal(diagnostic('ar-EG', 'MouseSensitivity is set more than once.'), 'MouseSensitivity متكرر ومش لازم يتحدد أكتر من مرة.');
    assert.equal(diagnostic('ar-EG', 'LeftStickDeadzone must be a whole percentage from 0 to 90.'), 'LeftStickDeadzone لازم يكون رقم صحيح من 0 لـ 90.');
    assert.equal(diagnostic('ar-EG', 'MouseSensitivity must be a number greater than 0 and at most 10.'), 'MouseSensitivity لازم يكون رقم أكبر من 0 وبحد أقصى 10.');
    assert.equal(diagnostic('ar-EG', 'MouseCurve must be a number from 0.2 to 5.'), 'MouseCurve لازم يكون رقم من 0.2 لـ 5.');
    assert.equal(diagnostic('ar-EG', 'MadeUp: unknown input setting.'), 'الإعداد \u2066MadeUp\u2069 مش معروف.');
});

test('TURBO and TurboRateHz diagnostics are translated in each locale that translates the native messages', () => {
    assert.equal(diagnostic('pt-BR', 'Cross: Turbo can only be used on a pad button.'), 'Cross: Turbo só pode ser usado em um botão do controle.');
    assert.equal(diagnostic('pt-BR', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz deve ser um número inteiro de 1 a 30.');
    assert.equal(diagnostic('es', 'Cross: Turbo cannot use the mouse wheel.'), 'Cross: Turbo no puede usar la rueda del ratón.');
    assert.equal(diagnostic('es', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz debe ser un número entero de 1 a 30.');
    assert.equal(diagnostic('fr', 'Cross: Turbo cannot use the mouse wheel.'), 'Cross : Turbo ne peut pas utiliser la molette de la souris.');
    assert.equal(diagnostic('fr', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz doit être un nombre entier de 1 à 30.');
    assert.equal(diagnostic('de', 'Cross: Turbo can only be used on a pad button.'), 'Cross: Turbo lässt sich nur auf einer Controller-Taste verwenden.');
    assert.equal(diagnostic('de', 'Cross: Turbo cannot use the mouse wheel.'), 'Cross: Turbo kann das Mausrad nicht verwenden.');
    assert.equal(diagnostic('de', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz muss eine ganze Zahl von 1 bis 30 sein.');
    assert.equal(diagnostic('sv', 'Cross: Turbo can only be used on a pad button.'), 'Cross: Turbo kan bara användas på en pad-knapp.');
    assert.equal(diagnostic('sv', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz måste vara ett heltal från 1 till 30.');
    assert.equal(diagnostic('ar-EG', 'Cross: Turbo cannot use the mouse wheel.'), 'Cross: Turbo مينفعش يستخدم عجلة الماوس.');
    assert.equal(diagnostic('ar-EG', 'TurboRateHz must be a whole number from 1 to 30.'), 'TurboRateHz لازم يكون رقم صحيح من 1 لـ 30.');
});

test('Turbo errors keep the action, mode token and rate limits', () => {
    const {errors} = parseIni('Shake = TURBO KEY:X\nCross = TURBO WHEEL:Up\nTurboRateHz = 31');
    assert.deepEqual(errors.map(({message}) => diagnostic('tr', message)), [
        'Shake: Turbo yalnızca kumanda düğmelerinde kullanılabilir.',
        'Cross: Turbo fare tekerleğiyle kullanılamaz.',
        'TurboRateHz, 1 ile 30 arasında bir tam sayı olmalıdır.'
    ]);
    assert.deepEqual(errors.map(({message}) => diagnostic('zh-Hans', message)), [
        'Shake: Turbo 只能用于手柄按键。',
        'Cross: Turbo 不能用于鼠标滚轮。',
        'TurboRateHz 必须是 1 到 30 之间的整数。'
    ]);
    const [mode] = validate([{action: 'Cross', type: 'KEY', value: 'F', mode: 'RAPID'}]).errors;
    const [rejected] = parseIni('Mode must be TURBO. = KEY:F').errors;
    for (const code of controllerLocales) {
        const translated = diagnostic(code, mode.message);
        assert.match(translated, /^Cross\b.*\bTURBO\b/u, code);
        assert.doesNotMatch(translated, /Mode must be/u, code);
        assert.match(diagnostic(code, rejected.message), /^\u2066?Mode must be TURBO\./u, code);
    }
});

test('Portuguese diagnostics keep action and type tokens', () => {
    assert.equal(diagnostic('pt-BR', 'Cross: Unknown or empty KEY value.'), 'Cross: Valor KEY desconhecido ou vazio.');
    assert.equal(diagnostic('pt-BR', 'Cross: duplicate KEY:F will be omitted.'), 'Cross: duplicado KEY:F será omitido.');
    assert.equal(diagnostic('pt-BR', 'Composition and dead keys are ambiguous. Select an SDL key from the list.'), 'A composição e as teclas mortas são ambíguas. Escolha uma tecla SDL na lista.');
    assert.equal(diagnostic('pt-BR', 'Unexpected diagnostic'), 'Unexpected diagnostic');
    assert.equal(diagnostic('pt-BR', 'ToggleActions has an empty action name.'), 'ToggleActions contém um nome de ação vazio.');
    assert.equal(diagnostic('pt-BR', "ToggleActions: unknown action 'Jump'."), "ToggleActions: ação 'Jump' desconhecida.");
    assert.equal(diagnostic('pt-BR', "ToggleActions only lists pad buttons, not 'LeftStickUp'."), "ToggleActions aceita apenas botões do controle, não 'LeftStickUp'.");
});

test('French diagnostics keep action, setting and type tokens', () => {
    assert.equal(diagnostic('fr', 'Cross: Unknown or empty KEY value.'), 'Cross : Valeur KEY inconnue ou vide.');
    assert.equal(diagnostic('fr', 'Cross : Unknown or empty KEY value.'), 'Cross : Valeur KEY inconnue ou vide.');
    assert.equal(diagnostic('fr', 'Cross: duplicate KEY:F will be omitted.'), 'Cross : l’entrée KEY:F en double sera omise.');
    assert.equal(diagnostic('fr', 'MouseSensitivity must be a number greater than 0 and at most 10.'), 'MouseSensitivity doit être un nombre supérieur à 0 et inférieur ou égal à 10.');
    assert.equal(diagnostic('fr', 'StickModifierScale must be a number from 0.05 to 1.'), 'StickModifierScale doit être un nombre de 0.05 à 1.');
    assert.equal(diagnostic('fr', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a : la valeur doit être un bouton PlayStation ou None.');
    assert.equal(diagnostic('fr', 'SDLButton:a is set more than once.'), 'SDLButton:a est défini plus d’une fois.');
    assert.equal(diagnostic('fr', 'Binding: Unknown or empty action.'), 'Entrée : Action inconnue ou vide.');
    assert.equal(diagnostic('fr', 'KEY:C controls TogglePerformanceOverlay and Circle (built-in).'), 'KEY:C déclenche TogglePerformanceOverlay et Circle (par défaut).');
    assert.equal(diagnostic('fr', 'KEY:Keypad : controls Triangle and L1.'), 'KEY:Keypad : déclenche Triangle et L1.');
    assert.equal(diagnostic('fr', 'Expected Action = TYPE:VALUE.'), 'Format attendu : Action = TYPE:VALUE.');
    assert.equal(diagnostic('fr', 'ToggleActions has an empty action name.'), 'ToggleActions contient un nom d’action vide.');
    assert.equal(diagnostic('fr', "ToggleActions: unknown action 'Jump'."), "ToggleActions : action 'Jump' inconnue.");
    assert.equal(diagnostic('fr', "ToggleActions only lists pad buttons, not 'LeftStickUp'."), "ToggleActions n’accepte que des boutons de manette, pas 'LeftStickUp'.");
    assert.equal(diagnostic('fr', captureKey({key: 'Dead', code: 'BracketRight'}).error), 'Les touches mortes et de composition sont ambiguës. Choisissez une touche SDL dans la liste.');
    assert.equal(diagnostic('fr', 'Unexpected diagnostic'), 'Unexpected diagnostic');
    assert.equal(diagnostic('fr', 'Le fichier INI doit faire moins de 1 MiB.'), 'Le fichier INI doit faire moins de 1 MiB.');
});

test('Spanish diagnostics keep action, setting and type tokens', () => {
    assert.equal(diagnostic('es', 'Cross: Unknown or empty KEY value.'), 'Cross: Valor KEY desconocido o vacío.');
    assert.equal(diagnostic('es', 'Cross: duplicate KEY:F will be omitted.'), 'Cross: se omitirá la entrada duplicada KEY:F.');
    assert.equal(diagnostic('es', 'Cross cannot use WHEEL.'), 'Cross no puede usar WHEEL.');
    assert.equal(diagnostic('es', 'MouseSensitivity must be a number greater than 0 and at most 10.'), 'MouseSensitivity debe ser un número mayor que 0 y como máximo 10.');
    assert.equal(diagnostic('es', 'StickModifierScale must be a number from 0.05 to 1.'), 'StickModifierScale debe ser un número de 0.05 a 1.');
    assert.equal(diagnostic('es', 'LeftStickDeadzone must be a whole percentage from 0 to 90.'), 'LeftStickDeadzone debe ser un porcentaje entero de 0 a 90.');
    assert.equal(diagnostic('es', 'MouseStickTarget must be LEFT or RIGHT.'), 'MouseStickTarget debe ser LEFT o RIGHT.');
    assert.equal(diagnostic('es', 'MadeUp: unknown input setting.'), 'MadeUp: ajuste de entrada desconocido.');
    assert.equal(diagnostic('es', 'MouseSensitivity is set more than once.'), 'MouseSensitivity está definido más de una vez.');
    assert.equal(diagnostic('es', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a: el valor debe ser un botón de PlayStation o None.');
    assert.equal(diagnostic('es', 'SDLButton:a is set more than once.'), 'SDLButton:a está definido más de una vez.');
    assert.equal(diagnostic('es', "Unknown SDL controller button 'leftx'."), "Botón de mando SDL desconocido: 'leftx'.");
    assert.equal(diagnostic('es', 'Binding: Unknown or empty action.'), 'Entrada: Acción desconocida o vacía.');
    assert.equal(diagnostic('es', 'KEY:C controls TogglePerformanceOverlay and Circle (built-in).'), 'KEY:C controla TogglePerformanceOverlay y Circle (predeterminado).');
    assert.equal(diagnostic('es', 'Expected Action = TYPE:VALUE.'), 'Formato esperado: Action = TYPE:VALUE.');
    assert.equal(diagnostic('es', 'Duplicate binding ignored.'), 'Entrada duplicada ignorada.');
    assert.equal(diagnostic('es', 'ToggleActions has an empty action name.'), 'ToggleActions contiene un nombre de acción vacío.');
    assert.equal(diagnostic('es', "ToggleActions: unknown action 'Jump'."), "ToggleActions: acción 'Jump' desconocida.");
    assert.equal(diagnostic('es', "ToggleActions only lists pad buttons, not 'LeftStickUp'."), "ToggleActions solo admite botones del mando, no 'LeftStickUp'.");
    assert.equal(diagnostic('es', captureKey({key: 'Dead', code: 'BracketRight'}).error), 'Las teclas muertas y de composición son ambiguas. Elige una tecla SDL de la lista.');
    assert.equal(diagnostic('es', 'Unexpected diagnostic'), 'Unexpected diagnostic');
});

test('German diagnostics keep action, setting and type tokens', () => {
    assert.equal(diagnostic('de', 'Cross: Unknown or empty KEY value.'), 'Cross: Unbekannter oder leerer KEY-Wert.');
    assert.equal(diagnostic('de', 'Cross: duplicate KEY:F will be omitted.'), 'Cross: die doppelte Eingabe KEY:F wird weggelassen.');
    assert.equal(diagnostic('de', 'Cross cannot use WHEEL.'), 'Cross kann WHEEL nicht verwenden.');
    assert.equal(diagnostic('de', 'MouseSensitivity must be a number greater than 0 and at most 10.'), 'MouseSensitivity muss eine Zahl größer als 0 und höchstens 10 sein.');
    assert.equal(diagnostic('de', 'StickModifierScale must be a number from 0.05 to 1.'), 'StickModifierScale muss eine Zahl von 0.05 bis 1 sein.');
    assert.equal(diagnostic('de', 'LeftStickDeadzone must be a whole percentage from 0 to 90.'), 'LeftStickDeadzone muss ein ganzzahliger Prozentwert von 0 bis 90 sein.');
    assert.equal(diagnostic('de', 'MouseStickTarget must be LEFT or RIGHT.'), 'MouseStickTarget muss LEFT oder RIGHT sein.');
    assert.equal(diagnostic('de', 'MadeUp: unknown input setting.'), 'MadeUp: unbekannte Eingabeeinstellung.');
    assert.equal(diagnostic('de', 'SDLButton:a: expected a PlayStation button or None.'), 'SDLButton:a: PlayStation-Taste oder None erwartet.');
    assert.equal(diagnostic('de', 'SDLButton:a is set more than once.'), 'SDLButton:a ist mehrfach gesetzt.');
    assert.equal(diagnostic('de', "Unknown SDL controller button 'leftx'."), "Unbekannte SDL-Controllertaste 'leftx'.");
    assert.equal(diagnostic('de', 'Binding: Unknown or empty action.'), 'Eingabe: Unbekannte oder leere Aktion.');
    assert.equal(diagnostic('de', 'KEY:C controls TogglePerformanceOverlay and Circle (built-in).'), 'KEY:C steuert TogglePerformanceOverlay und Circle (Standard).');
    assert.equal(diagnostic('de', 'Expected Action = TYPE:VALUE.'), 'Erwartetes Format: Action = TYPE:VALUE.');
    assert.equal(diagnostic('de', 'Duplicate binding ignored.'), 'Doppelte Eingabe ignoriert.');
    assert.equal(diagnostic('de', 'ToggleActions has an empty action name.'), 'ToggleActions enthält einen leeren Aktionsnamen.');
    assert.equal(diagnostic('de', "ToggleActions: unknown action 'Jump'."), "ToggleActions: unbekannte Aktion 'Jump'.");
    assert.equal(diagnostic('de', "ToggleActions only lists pad buttons, not 'LeftStickUp'."), "ToggleActions erlaubt nur Controller-Tasten, nicht 'LeftStickUp'.");
    assert.equal(diagnostic('de', captureKey({key: 'Dead', code: 'BracketRight'}).error), 'Tottasten und Kompositionstasten sind nicht eindeutig. Wähle eine SDL-Taste aus der Liste.');
    assert.equal(diagnostic('de', 'Unexpected diagnostic'), 'Unexpected diagnostic');
});

test('German supplies every interface message', () => {
    for (const key of Object.keys(messages.en)) {
        assert.equal(typeof messages.de[key], 'string', key);
        assert.notEqual(messages.de[key].trim(), '', key);
    }
    for (const key of Object.keys(messages.de)) assert.ok(Object.hasOwn(messages.en, key), key);
});

test('every diagnostic of an invalid INI reads in the selected language', () => {
    const source = [
        'Cross = KEY:NotAKey', 'Jump = KEY:A', 'Cross = KEY:F', 'Cross = KEY:F', 'Circle = KEY:Q', 'Square = KEY:Q',
        'garbage line', 'Square = BOGUS:1', 'MouseSensitivity = 50', 'MouseCurve = 2', 'MouseCurve = 3',
        'LeftStickDeadzone = 95', 'StickModifierScale = 3', 'MouseStickTarget = UP', 'ToggleActions = R2,,L1',
        'SDLButton:a = Jump', 'SDLButton:b = Cross', 'SDLButton:b = Circle', 'SDLButton:leftx = Cross',
        'SDLAxis:a = Cross', 'SDLAxis:leftx = Cross', 'SDLAxis:lefty = None', 'SDLAxis:lefty = LeftStickY', 'SDLAxis:lefttrigger = LeftStickX',
    ].join('\n');
    const {errors, warnings} = parseIni(source);
    const reported = [...errors, ...warnings].map(item => item.message);
    assert.ok(reported.length >= 14);
    const english = /\b(must|Unknown|unknown|cannot|duplicate|Duplicate|expected|Expected|controls|built-in|more than once|only lists|has an empty)\b/u;
    for (const {code} of locales) {
        if (code === 'en') continue;
        for (const message of reported) {
            const translated = diagnostic(code, message);
            assert.notEqual(translated, message, `${code}: ${message}`);
            assert.doesNotMatch(translated, english, `${code}: ${message} -> ${translated}`);
        }
    }
});

test('inherited property names fall back to the original message', () => {
    for (const locale of ['xx', 'constructor', 'toString', '__proto__', 'hasOwnProperty']) {
        assert.equal(diagnostic(locale, 'Unexpected diagnostic'), 'Unexpected diagnostic');
    }
});

test('Spanish, Portuguese and German translate the per-game profile field', () => {
    for (const code of ['es', 'pt-BR', 'de']) {
        for (const key of ['profileTitleId', 'profileTitleIdHelp', 'profileTitleIdError']) {
            assert.equal(typeof messages[code][key], 'string', `${code}: ${key}`);
            assert.notEqual(messages[code][key], messages.en[key], `${code}: ${key}`);
        }
    }
});

for (const key of ['replaceHelp', 'faq3Answer']) {
    test(`${key} distinguishes a profile download from copied INI text`, () => {
        assert.match(messages.en[key], /Title ID.*filename/u);
        assert.match(messages.en[key], /only the INI text/u);
        assert.match(messages.en[key], /fix any errors/iu);
        if (key === 'faq3Answer') assert.match(messages.en[key], /after closing this tab/u);
        for (const {code} of locales) {
            const help = translate(code, key);
            for (const button of ['download', 'copy']) {
                assert.ok(help.includes(translate(code, button)), `${code} ${key}: ${button}`);
            }
        }
    });
}

test('the discard dialog fallback matches the English guidance', () => {
    const html = readFileSync(new URL('../index.html', import.meta.url), 'utf8');
    const fallback = /<p\b[^>]*\bdata-i18n="replaceHelp"[^>]*>([^<]*)<\/p>/u.exec(html);
    assert.equal(fallback?.[1], messages.en.replaceHelp);
});

test('every translated title ID error states the native title ID length limit', () => {
    const source = readFileSync(new URL('../../../core/libs/prx/libScePad/include/InputMapping.hpp', import.meta.url), 'utf8');
    const [, limit] = source.match(/MaxTitleIdLength = (\d+);/u);
    for (const {code} of locales) {
        const message = messages[code].profileTitleIdError;
        const spellings = [limit, new Intl.NumberFormat(code).format(Number(limit))];
        assert.ok(spellings.some(spelling => message.includes(spelling)), `${code}: ${message}`);
    }
});
