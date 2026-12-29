"""Builds hardware/kicad/lib/cryocooler.kicad_sym: clean on-grid symbols for
parts missing from KiCad.
"""

import math
from pathlib import Path

import sexpr

OUT = Path(__file__).resolve().parent.parent / 'lib' / 'cryocooler.kicad_sym'
GRID = 2.54


def f(value):
    text = f'{value:.4f}'.rstrip('0').rstrip('.')
    return '0' if text in ('-0', '') else text


def pin_line(side, number, name, ptype, x, y, hide=False, length=GRID):
    angle = {'left': 0, 'right': 180, 'top': 270, 'bottom': 90}[side]
    hidden = ' (hide yes)' if hide else ''
    # a barred name is drawn smaller so its bar clears the pin above
    size = '1' if '~{' in name else '1.27'
    return (
        f'\t\t\t(pin {ptype} line (at {f(x)} {f(y)} {angle}) (length '
        f'{length}){hidden}\n'
        f'\t\t\t\t(name "{name}" (effects (font (size {size} {size}))))\n'
        f'\t\t\t\t(number "{number}" (effects (font (size 1.27 '
        f'1.27))))\n\t\t\t)'
    )


def symbol(
    name,
    ref,
    description,
    datasheet,
    footprint,
    left=(),
    right=(),
    top=(),
    bottom=(),
    keywords='',
    y_override=None,
    tip_x=None,
    half_height_min=0.0,
    pin_length=GRID,
):
    """Each pin: (number_or_list, name, type). A list of numbers stacks them on
    one location.

    y_override maps a pin number to its fixed y (mm) on the left/right sides;
    tip_x fixes the side-pin tip x.
    """
    y_override = y_override or {}

    def longest(pins):
        return max([len(p[1]) for p in pins if p] or [0])

    half_width = max(
        7.62,
        math.ceil((longest(left) + longest(right)) * 0.75 / 2.54) * 2.54 / 1.0
        + 2.54,
    )
    edge_width = (max(len(top), len(bottom), 1) - 1) * GRID + GRID
    half_width = max(half_width, math.ceil(edge_width / GRID) * GRID)
    if tip_x is not None:
        half_width = tip_x - GRID
    rows = max(len(left), len(right), 1)
    half_height = max(
        rows * GRID / 2 + GRID, 5.08 if (top or bottom) else 2.54
    )
    if y_override:
        half_height = max(
            half_height, max(abs(v) for v in y_override.values()) + GRID
        )
    half_height = math.ceil(max(half_height, half_height_min) / GRID) * GRID
    lines = []

    def place(side, pins):
        count = len(pins)
        for index, pin in enumerate(pins):
            if pin is None:
                continue
            numbers, pname, ptype = pin
            if side in ('left', 'right'):
                y = (
                    half_height
                    - GRID * (index + 1)
                    - (half_height - GRID * (rows + 1) / 1.0) / 2
                )
                first = numbers[0] if isinstance(numbers, list) else numbers
                y = y_override.get(
                    first,
                    round((half_height - GRID - index * GRID) / 1.27) * 1.27,
                )
                x = (
                    -(half_width + pin_length)
                    if side == 'left'
                    else half_width + pin_length
                )
            else:
                x = (index - (count - 1) / 2) * 2 * GRID
                y = (
                    half_height + pin_length
                    if side == 'top'
                    else -(half_height + pin_length)
                )
            numbers = numbers if isinstance(numbers, list) else [numbers]
            for position, number in enumerate(numbers):
                # extra stacked pins are hidden and passive so they don't
                # create implicit power nets
                lines.append(
                    pin_line(
                        side,
                        number,
                        pname,
                        'passive' if position else ptype,
                        x,
                        y,
                        hide=position > 0,
                        length=pin_length,
                    )
                )

    place('left', left)
    place('right', right)
    place('top', top)
    place('bottom', bottom)
    props = [
        ('Reference', ref, half_width, half_height + GRID, 'left'),
        ('Value', name, -half_width, half_height + GRID, 'left'),
        ('Footprint', footprint, 0, 0, None),
        ('Datasheet', datasheet, 0, 0, None),
        ('Description', description, 0, 0, None),
        ('ki_keywords', keywords, 0, 0, None),
    ]
    out = [
        f'\t(symbol "{name}"',
        '\t\t(pin_names (offset 1.016))',
        '\t\t(exclude_from_sim no)',
        '\t\t(in_bom yes)',
        '\t\t(on_board yes)',
        '\t\t(in_pos_files yes)',
        '\t\t(duplicate_pin_numbers_are_jumpers no)',
    ]
    for key, value, x, y, justify in props:
        hide = ' (hide yes)' if key not in ('Reference', 'Value') else ''
        just = f' (justify {justify})' if justify else ''
        out.append(
            f'\t\t(property "{key}" "{value}" (at {f(x)} {f(y)} 0) (show_name '
            f'no) (do_not_autoplace no){hide} '
            f'(effects (font (size 1.27 1.27)){just}))'
        )
    out.append(f'\t\t(symbol "{name}_0_1"')
    out.append(
        f'\t\t\t(rectangle (start {f(-half_width)} {f(half_height)}) (end '
        f'{f(half_width)} {f(-half_height)}) '
        f'(stroke (width 0.254) (type default)) (fill (type background)))'
    )
    out.append('\t\t)')
    out.append(f'\t\t(symbol "{name}_1_1"')
    out.extend(lines)
    out.append('\t\t)')
    out.append('\t)')
    return '\n'.join(out)


def from_stock(
    lib,
    stock_name,
    name,
    ref,
    left=(),
    right=(),
    top=(),
    bottom=(),
    keywords='',
    keep_rows=False,
    half_height_min=0.0,
    y_map=None,
    extra_pins=None,
):
    """Re-lays-out a stock-library symbol: each side lists pin numbers (a list
    stacks pins on one spot).

    Pin names and electrical types are copied from the stock symbol, so only
    the positions change. extra_pins = {number: (name, type)} adds pins the stock
    symbol lacks, such as an exposed pad.
    """
    stock = sexpr.stock_symbol(lib, stock_name)
    info = {
        number: (pin_name, ptype)
        for number, pin_name, _x, _y, _a, _l, ptype in sexpr.pins(stock)
    }
    info.update(extra_pins or {})

    stock_y = {
        number: y for number, _n, _x, y, _a, _l, _t in sexpr.pins(stock)
    }

    def side(numbers):
        result = []
        for entry in numbers:
            if entry is None:
                result.append(None)
                continue
            first = entry[0] if isinstance(entry, list) else entry
            pin_name, ptype = info[first]
            result.append((entry, pin_name, ptype))
        return result

    props = {
        sexpr.sval(p[1]): sexpr.sval(p[2])
        for p in sexpr.find_all(stock, 'property')
    }
    y_override = dict(y_map) if y_map else None
    tip_x = None
    if keep_rows:
        y_override = {
            pin: stock_y[pin]
            for pin in list(left) + list(right)
            if pin is not None
        }
        tip_x = max(
            abs(info_x)
            for _n, _p, info_x, _y, _a, _l, _t in sexpr.pins(stock)
            if _a in (0.0, 180.0)
        )
    return symbol(
        name,
        ref,
        props.get('Description', ''),
        props.get('Datasheet', ''),
        props.get('Footprint', ''),
        left=side(left),
        right=side(right),
        top=side(top),
        bottom=side(bottom),
        keywords=keywords,
        y_override=y_override,
        tip_x=tip_x,
        half_height_min=half_height_min,
    )


def stock_copy(lib, stock_name, name, props, extra_pins=()):
    """A stock symbol under a new name with the same pins and drawing, new
    property values, and extra pins: (copy_of, number, name, x, y, angle), each
    copied from an existing pin's style.
    """
    import copy

    node = copy.deepcopy(sexpr.stock_symbol(lib, stock_name))
    node[1] = ('s', name)
    for child in node[2:]:
        if not (isinstance(child, list) and child):
            continue
        if child[0] == 'property' and sexpr.sval(child[1]) in props:
            child[2] = ('s', props[sexpr.sval(child[1])])
        if child[0] == 'symbol':
            child[1] = ('s', sexpr.sval(child[1]).replace(stock_name, name, 1))
    units = [child for child in node if isinstance(child, list) and child and child[0] == 'symbol']
    for source, number, pin_name, x, y, angle in extra_pins:
        for unit in units:
            for pin in sexpr.find_all(unit, 'pin'):
                if sexpr.sval(sexpr.find_all(pin, 'number')[0][1]) != source:
                    continue
                added = copy.deepcopy(pin)
                sexpr.find_all(added, 'at')[0][1:4] = [str(x), str(y), str(angle)]
                sexpr.find_all(added, 'number')[0][1] = ('s', number)
                sexpr.find_all(added, 'name')[0][1] = ('s', pin_name)
                unit.append(added)
    return sexpr.dump(node, 1)


def us_resistor_pack(name, props):
    """Device:R_Pack04_Split (four isolated resistors, one per unit, pins n and
    9 - n) redrawn with the R_US zig-zag, so array elements match the discrete
    resistors on the sheets.
    """
    import copy

    stock_name = 'R_Pack04_Split'
    node = copy.deepcopy(sexpr.stock_symbol('Device', stock_name))
    zigzag = next(
        child
        for child in sexpr.stock_symbol('Device', 'R_US')
        if isinstance(child, list) and child[0] == 'symbol'
        and sexpr.sval(child[1]) == 'R_US_0_1'
    )
    node[1] = ('s', name)
    for child in node[2:]:
        if not (isinstance(child, list) and child):
            continue
        if child[0] == 'property' and sexpr.sval(child[1]) in props:
            child[2] = ('s', props[sexpr.sval(child[1])])
        if child[0] == 'symbol':
            child[1] = ('s', sexpr.sval(child[1]).replace(stock_name, name, 1))
            if sexpr.sval(child[1]).endswith('_0_1'):
                child[2:] = copy.deepcopy(zigzag[2:])
    return sexpr.dump(node, 1)


def split_clamp(name, ref, description, datasheet, footprint, io_pins, ground_pin):
    """Multi-unit ESD clamp: one unit per I/O pin (pin on top, so the unit hangs
    off the line it protects) and a last unit holding the ground pin."""
    props = [
        ('Reference', ref, 3.81, 1.27, 'left'),
        ('Value', name, 3.81, -1.27, 'left'),
        ('Footprint', footprint, 0, 0, None),
        ('Datasheet', datasheet, 0, 0, None),
        ('Description', description, 0, 0, None),
        ('ki_keywords', 'esd tvs', 0, 0, None),
    ]
    out = [
        f'\t(symbol "{name}"',
        '\t\t(pin_names (offset 0.508))',
        '\t\t(exclude_from_sim no)',
        '\t\t(in_bom yes)',
        '\t\t(on_board yes)',
        '\t\t(in_pos_files yes)',
        '\t\t(duplicate_pin_numbers_are_jumpers no)',
    ]
    for key, value, x, y, justify in props:
        hide = ' (hide yes)' if key not in ('Reference', 'Value') else ''
        just = f' (justify {justify})' if justify else ''
        out.append(
            f'\t\t(property "{key}" "{value}" (at {f(x)} {f(y)} 0) (show_name '
            f'no) (do_not_autoplace no){hide} '
            f'(effects (font (size 1.27 1.27)){just}))'
        )
    units = [('top', number, pname) for number, pname in io_pins]
    units.append(('bottom', ground_pin, 'GND'))
    for index, (side, number, pname) in enumerate(units, start=1):
        y = 2 * GRID if side == 'top' else -2 * GRID
        out.append(f'\t\t(symbol "{name}_{index}_1"')
        out.append(
            f'\t\t\t(rectangle (start {f(-GRID)} {f(GRID)}) (end {f(GRID)} {f(-GRID)}) '
            '(stroke (width 0.254) (type default)) (fill (type background)))'
        )
        out.append(pin_line(side, number, pname, 'passive', 0, y))
        out.append('\t\t)')
    out.append('\t)')
    return '\n'.join(out)


SYMBOLS = [
    us_resistor_pack(
        'R_Pack04_Split_US',
        {
            'Footprint': 'Resistor_SMD:R_Array_Convex_4x0402',
            'Description': 'Four isolated resistors in one 2.0 x 1.0 mm package (Yageo '
            'YC124), one element per unit',
        },
    ),
    symbol(
        'MJ-3523-SMT-TR',
        'J',
        'Same Sky 3.5 mm mono jack with tip switch, right angle, SMT',
        'https://www.sameskydevices.com/product/resource/mj-3523-smt.pdf',
        'cryocooler:SameSky_MJ-3523-SMT-TR_3.5mm_Horizontal_SMD',
        left=[
            ('2', 'TIP', 'passive'),
            ('1', 'SLEEVE', 'passive'),
            ('10', 'SWITCH', 'passive'),
        ],
        keywords='audio jack 3.5mm',
    ),
    symbol(
        'INA239AIDGSR',
        'U',
        'TI 85 V, 16-bit SPI power monitor with 5 uV offset, VSSOP-10',
        'https://www.ti.com/lit/ds/symlink/ina239.pdf',
        'Package_SO:TSSOP-10_3x3mm_P0.5mm',
        left=[
            ('8', 'VBUS', 'input'),
            ('9', 'IN-', 'input'),
            ('10', 'IN+', 'input'),
        ],
        right=[
            ('1', '~{CS}', 'input'),
            ('5', 'SCLK', 'input'),
            ('2', 'SDI', 'input'),
            ('4', 'SDO', 'tri_state'),
            ('3', '~{ALERT}', 'open_collector'),
        ],
        top=[('6', 'VS', 'power_in')],
        bottom=[('7', 'GND', 'power_in')],
        keywords='power monitor spi',
    ),
    symbol(
        'LT3097ADJC',
        'U',
        'Analog Devices dual 500 mA positive/negative ultra-low noise LDO '
        'with power good, 22-lead DFN. Pads 23 (GND) and 24 (INN) are the '
        'exposed pads',
        'https://www.analog.com/media/en/technical-documentation/'
        'data-sheets/lt3097.pdf',
        'cryocooler:DFN-22-2EP_6x3mm_P0.5mm_LT3097',
        left=[
            (['1', '2'], 'INP', 'power_in'),
            ('3', 'ENP/UVP', 'input'),
            (['6', '7', '24'], 'INN', 'power_in'),
            ('8', 'ENN/UVN', 'input'),
        ],
        right=[
            (['21', '22'], 'OUTP', 'power_out'),
            ('20', 'OUTSP', 'input'),
            ('17', 'PGFBP', 'input'),
            ('4', 'PGP', 'open_collector'),
            ('18', 'SETP', 'passive'),
            (['15', '16'], 'OUTN', 'power_out'),
            ('14', 'OUTSN', 'input'),
            ('10', 'PGFBN', 'input'),
            ('9', 'PGN', 'open_collector'),
            ('12', 'SETN', 'passive'),
        ],
        bottom=[
            ('5', 'ILIMP', 'passive'),
            (['13', '19', '23'], 'GND', 'power_in'),
            ('11', 'ILIMN', 'passive'),
        ],
        keywords='dual ldo low noise power good',
        # pin rows in mm above the symbol centre: the positive group sits on
        # top, the negative group below, each with room for its feedback parts
        y_override={
            '1': 30.48,
            '3': 27.94,
            '6': -12.7,
            '8': -15.24,
            '21': 30.48,
            '20': 27.94,
            '17': 22.86,
            '4': 17.78,
            '18': 7.62,
            '15': -12.7,
            '14': -15.24,
            '10': -20.32,
            '9': -25.4,
            '12': -35.56,
        },
    ),
    symbol(
        '74AHCT1G125GM',
        'U',
        'Nexperia single 3-state buffer, TTL inputs (VIH 2.0 V at 4.5-5.5 V), VCC 4.5-5.5 V, '
        '+/-8 mA, XSON6 SOT886 1.0 x 1.45 mm. Pin 5 is not connected',
        'https://assets.nexperia.com/documents/data-sheet/74AHC_AHCT1G125.pdf',
        'cryocooler:Nexperia_XSON-6_SOT886_1.0x1.45mm_P0.5mm',
        left=[('2', 'A', 'input')],
        right=[('4', 'Y', 'tri_state'), ('5', 'NC', 'no_connect')],
        top=[('6', 'VCC', 'power_in')],
        bottom=[('1', '~{OE}', 'input'), ('3', 'GND', 'power_in')],
        keywords='buffer level shifter',
    ),
    symbol(
        '74LV1T34GX',
        'U',
        'Nexperia single-supply translating buffer: VIH 1.37 V at VCC 3.0-3.3 V, so 1.8 V '
        'logic in, VCC-level out; inputs 5 V tolerant. X2SON5 SOT1226-3 0.8 x 0.8 mm. '
        'Pin 1 is n.c.; tied to GND to escape the centre GND land',
        'https://assets.nexperia.com/documents/data-sheet/74LV1T34.pdf',
        'cryocooler:Nexperia_X2SON-5_SOT1226-3_0.8x0.8mm_P0.5mm',
        left=[('2', 'A', 'input')],
        right=[('4', 'Y', 'output')],
        top=[('5', 'VCC', 'power_in')],
        bottom=[('1', 'NC', 'passive'), ('3', 'GND', 'power_in')],
        keywords='buffer level shifter translator',
    ),
    symbol(
        'ADT7320UCPZ',
        'U',
        'Analog Devices 16-bit SPI temperature sensor, +/-0.2 C typ -10..85 C, 2.7-5.5 V, '
        'SPI mode 3 (SCLK idles high), DOUT released after CS rises, INT and CT open drain '
        '(10 k pull-ups), LFCSP-16 4 x 4 mm CP-16-17. Pins 5-8 and 13-16 are NC (not bonded: '
        'leave unconnected); exposed pad floating or GND',
        'https://www.analog.com/media/en/technical-documentation/data-sheets/ADT7320.pdf',
        'Package_DFN_QFN:UQFN-16-1EP_4x4mm_P0.65mm_EP2.6x2.6mm',
        left=[
            ('1', 'SCLK', 'input'),
            ('3', 'DIN', 'input'),
            ('4', '~{CS}', 'input'),
        ],
        right=[
            ('2', 'DOUT', 'tri_state'),
            ('9', '~{INT}', 'open_collector'),
            ('10', '~{CT}', 'open_collector'),
        ],
        top=[('12', 'VDD', 'power_in')],
        bottom=[('11', 'GND', 'power_in'), ('17', 'EP', 'passive')],
        keywords='temperature sensor spi ambient',
    ),
    symbol(
        '74HC154BQ',
        'U',
        'Nexperia 4-line to 16-line decoder, 2-6 V, active-low outputs, two active-low '
        'enables, DHVQFN24 SOT815-1. Exposed pad is not a supply pin: floating or VCC',
        'https://assets.nexperia.com/documents/data-sheet/74HC_HCT154.pdf',
        'cryocooler:Nexperia_SOT815-1_DHVQFN-24-1EP_3.5x5.5mm_P0.5mm',
        # outputs grouped by what they select: expansion, I/O, sensors,
        # signal chain
        left=[
            ('13', '~{Y11}', 'output'),
            ('14', '~{Y12}', 'output'),
            ('15', '~{Y13}', 'output'),
            None,
            ('4', '~{Y3}', 'output'),
            ('5', '~{Y4}', 'output'),
            ('10', '~{Y9}', 'output'),
            ('11', '~{Y10}', 'output'),
            None,
            ('3', '~{Y2}', 'output'),
            ('6', '~{Y5}', 'output'),
            ('7', '~{Y6}', 'output'),
            ('8', '~{Y7}', 'output'),
            ('9', '~{Y8}', 'output'),
            None,
            None,
            ('1', '~{Y0}', 'output'),
            ('2', '~{Y1}', 'output'),
            None,
            ('16', '~{Y14}', 'output'),
            ('17', '~{Y15}', 'output'),
        ],
        # enable on top, so its pull-up and the strap resistors on A0 and A2
        # hang on the pins' wires without crossing one another
        right=[
            ('18', '~{E0}', 'input'),
            None,
            ('23', 'A0', 'input'),
            ('22', 'A1', 'input'),
            ('21', 'A2', 'input'),
            ('20', 'A3', 'input'),
            None,
            ('19', '~{E1}', 'input'),
        ],
        top=[('24', 'VCC', 'power_in')],
        bottom=[('12', 'GND', 'power_in'), ('25', 'EP', 'passive')],
        keywords='decoder demultiplexer chip select',
    ),
    symbol(
        'TCAN3414DRBR',
        'U',
        'TI 3.3 V CAN FD transceiver, +-58 V bus fault protection, TXD dominant time-out, '
        'STB high = standby, SHDN high = shutdown (both low = normal mode), bus pins high '
        'impedance when unpowered, VSON-8 3 x 3 mm (DRB). Thermal pad to GND',
        'https://www.ti.com/lit/ds/symlink/tcan3414.pdf',
        'Package_SON:VSON-8-1EP_3x3mm_P0.65mm_EP1.65x2.4mm',
        left=[
            ('1', 'TXD', 'input'),
            ('4', 'RXD', 'output'),
            ('8', 'STB', 'input'),
            ('5', 'SHDN', 'input'),
        ],
        # CANL above CANH, the order of the display connector's pins
        right=[('6', 'CANL', 'bidirectional'), ('7', 'CANH', 'bidirectional')],
        top=[('3', 'VCC', 'power_in')],
        bottom=[('2', 'GND', 'power_in'), ('9', 'EP', 'passive')],
        keywords='can transceiver',
    ),
    symbol(
        'MCP23S08',
        'U',
        'Microchip 8-bit I/O expander, SPI (modes 0,0 and 1,1), 10 MHz at '
        '2.7-5.5 V, QFN-20 4 x 4 mm with exposed pad',
        'https://ww1.microchip.com/downloads/en/DeviceDoc/MCP23008-MCP23S08-Data-Sheet-20001919F.pdf',
        'Package_DFN_QFN:QFN-20-1EP_4x4mm_P0.5mm_EP2.7x2.7mm',
        # inputs on the left; the SPI pins together on the right, facing the
        # bus, then INT and the strapped RESET / address pins
        left=[
            ('9', 'GP0', 'bidirectional'),
            ('10', 'GP1', 'bidirectional'),
            ('11', 'GP2', 'bidirectional'),
            ('12', 'GP3', 'bidirectional'),
            ('13', 'GP4', 'bidirectional'),
            ('14', 'GP5', 'bidirectional'),
            ('15', 'GP6', 'bidirectional'),
            ('16', 'GP7', 'bidirectional'),
        ],
        right=[
            ('19', 'SCK', 'input'),
            ('20', 'SI', 'input'),
            ('1', 'SO', 'tri_state'),
            ('5', '~{CS}', 'input'),
            None,
            ('7', 'INT', 'output'),
            # room above RESET for its supply symbol
            None,
            None,
            None,
            ('4', '~{RESET}', 'input'),
            None,
            ('3', 'A0', 'input'),
            ('2', 'A1', 'input'),
        ],
        top=[('18', 'VDD', 'power_in')],
        bottom=[('17', 'VSS', 'power_in'), ('21', 'EP', 'passive')],
        keywords='spi gpio expander',
    ),
    # SRL05P7 (MCC DFN1510-6): same pin functions as the USBLC6-2SC6, with
    # 1-6 and 3-4 joined inside, so it reuses the stock symbol
    from_stock(
        'Power_Protection',
        'USBLC6-2SC6',
        'SRL05P7',
        'U',
        left=['4', '6'],
        right=['3', '1'],
        top=['5'],
        bottom=['2'],
        keywords='esd usb',
        half_height_min=7.62,
        y_map={'4': 2.54, '3': 2.54, '6': 0.0, '1': 0.0},
    ),
    from_stock(
        'Connector',
        '8P8C_Shielded',
        '8P8C_Shielded_Rails_At_Ends',
        'J',
        right=['4', '8', '7', '6', '5', '3', '1', '2'],
        bottom=['SH'],
        keywords='rj45 8p8c',
    ),
    # J14 Molex Micro-Lock Plus 2x4: pins in the RJ45 symbol's order, so the
    # IMU sheet keeps its layout
    from_stock(
        'Connector_Generic',
        'Conn_02x04_Odd_Even',
        'Conn_02x04_Rails_At_Ends',
        'J',
        right=['4', '8', '7', '6', '5', '3', '1', '2'],
        keywords='connector 2x04 micro-lock',
    ),
    # J14 on the controller: pins named for the signals, in the IMU filter's
    # channel order, supply on top and ground below (pin numbers as the
    # Molex part, drawing 5054480003-SD)
    symbol(
        'Conn_02x04_IMU_Cable',
        'J',
        'Molex Micro-Lock Plus 2x4, 1.25 mm, right angle SMT: cable to the off-board '
        'LSM6DSOX module',
        'https://www.molex.com/content/dam/molex/molex-dot-com/products/automated/'
        'en-us/salesdrawingpdf/505/505448/5054480891_sd.pdf',
        'cryocooler:Molex_Micro-Lock_Plus_505448-0891_2x04_P1.25mm_Horizontal',
        right=[
            ('8', 'INT2', 'passive'),
            ('7', 'INT1', 'passive'),
            ('6', 'MISO', 'passive'),
            ('5', '~{CS}', 'passive'),
            ('3', 'MOSI', 'passive'),
            ('1', 'SCK', 'passive'),
        ],
        top=[('4', '+3V3', 'passive')],
        bottom=[('2', 'GND', 'passive')],
        keywords='connector 2x04 micro-lock imu',
    ),
    symbol(
        'ACS37800KMACTR-015B5-SPI',
        'U',
        'Allegro isolated power monitor IC, +/-15 A, 5 V supply, SPI, SOIC-16W',
        'https://www.allegromicro.com/-/media/files/datasheets/'
        'acs37800-datasheet.pdf',
        'Package_SO:SOIC-16W_7.5x10.3mm_P1.27mm',
        left=[
            ('16', 'VINP', 'input'),
            ('15', 'VINN', 'input'),
            # room below the sense inputs for the divider's low resistor and
            # the ground symbols
            None,
            None,
            None,
            None,
            None,
            (['5', '6', '7', '8'], 'IP-', 'passive'),
            (['1', '2', '3', '4'], 'IP+', 'passive'),
        ],
        right=[
            ('10', 'MOSI', 'input'),
            ('11', 'SCLK', 'input'),
            ('9', '~{CS}', 'input'),
            ('12', 'MISO', 'output'),
        ],
        top=[('13', 'VCC', 'power_in')],
        bottom=[('14', 'GND', 'power_in')],
        keywords='current voltage power monitor',
    ),
    symbol(
        'ISOW7741DFMR',
        'U',
        'TI quad digital isolator with integrated DC-DC, 3 forward / 1 reverse, '
        '5 kVrms reinforced, SOIC-20W (DFM, 8.1 mm clearance)',
        'https://www.ti.com/lit/ds/symlink/isow7741.pdf',
        'cryocooler:TI_DFM0020A',
        left=[
            ('8', 'EN/FLT', 'input'),
            ('7', 'EN_IO1', 'input'),
            ('2', 'INA', 'input'),
            ('3', 'INB', 'input'),
            ('4', 'INC', 'input'),
            ('5', 'OUTD', 'output'),
        ],
        right=[
            ('14', 'EN_IO2', 'input'),
            ('13', 'VSEL', 'input'),
            ('19', 'OUTA', 'output'),
            ('18', 'OUTB', 'output'),
            ('17', 'OUTC', 'output'),
            ('16', 'IND', 'input'),
        ],
        top=[
            ('1', 'VIO', 'power_in'),
            ('9', 'VDD', 'power_in'),
            ('12', 'VISOOUT', 'power_out'),
            ('20', 'VISOIN', 'power_in'),
        ],
        bottom=[
            ('6', 'GNDIO', 'power_in'),
            ('10', 'GND1', 'power_in'),
            ('15', 'GISOIN', 'power_in'),
            ('11', 'GND2', 'power_in'),
        ],
        tip_x=20.32,
        keywords='isolator dcdc spi',
    ),
    symbol(
        'ADS1220IRVAR',
        'U',
        'TI 24-bit, 2-kSPS, 4-channel delta-sigma ADC with SPI, PGA and '
        'IDACs, VQFN-16 (RVA). Thermal pad to AVSS',
        'https://www.ti.com/lit/ds/symlink/ads1220.pdf',
        'Package_DFN_QFN:Texas_RVA_VQFN-16-1EP_3.5x3.5mm_P0.5mm_EP2.14x2.14mm',
        left=[
            ('16', '~{CS}', 'input'),
            ('15', 'SCLK', 'input'),
            ('14', 'DIN', 'input'),
            ('13', 'DOUT/~{DRDY}', 'tri_state'),
            ('12', '~{DRDY}', 'output'),
        ],
        right=[
            ('4', 'AIN3/REFN1', 'passive'),
            ('5', 'AIN2', 'passive'),
            ('8', 'AIN1', 'passive'),
            ('9', 'AIN0/REFP1', 'passive'),
            ('7', 'REFP0', 'input'),
        ],
        top=[('10', 'AVDD', 'power_in'), ('11', 'DVDD', 'power_in')],
        bottom=[
            ('6', 'REFN0', 'input'),
            ('3', 'AVSS', 'power_in'),
            ('2', 'DGND', 'power_in'),
            ('1', 'CLK', 'input'),
            ('17', 'EP', 'passive'),
        ],
        keywords='adc rtd spi',
    ),
    symbol(
        'LTC2954CDDB-2',
        'U',
        'Pushbutton on/off controller with open-drain EN# output, 3 x 2 mm DFN-8 '
        '(DDB). Exposed pad 9 may float or go to GND',
        'https://www.analog.com/media/en/'
        'technical-documentation/data-sheets/2954fb.pdf',
        'Package_DFN_QFN:DFN-8-1EP_2x3mm_P0.5mm_EP0.61x2.2mm',
        left=[('3', '~{PB}', 'input'), ('2', 'ONT', 'input')],
        top=[('4', 'VIN', 'power_in')],
        right=[
            ('5', '~{KILL}', 'input'),
            ('6', 'PDT', 'input'),
            ('7', '~{EN}', 'open_collector'),
            ('8', '~{INT}', 'open_collector'),
        ],
        bottom=[('1', 'GND', 'power_in'), ('9', 'EP', 'passive')],
        keywords='power button',
        # keeps the width it had before PB got its bar (the sizing counts ~{ })
        tip_x=12.7,
    ),
    symbol(
        'AONR21307',
        'Q',
        'AOS P-channel MOSFET, -30 V, 11 mOhm at -10 V, 3 x 3 mm DFN',
        'https://www.aosmd.com/res/datasheets/AONR21307.pdf',
        'cryocooler:AOS_DFN3x3A_8L_EP1',
        left=[('4', 'G', 'input')],
        right=[
            (['1', '2', '3'], 'S', 'passive'),
            (['5', '6', '7', '8'], 'D', 'passive'),
        ],
        keywords='pmos power switch',
    ),
    symbol(
        'AONR21307_PASS',
        'Q',
        'AOS P-channel MOSFET, -30 V, 11 mOhm at -10 V, 3 x 3 mm DFN; drawn as a series '
        'pass switch',
        'https://www.aosmd.com/res/datasheets/AONR21307.pdf',
        'cryocooler:AOS_DFN3x3A_8L_EP1',
        left=[(['1', '2', '3'], 'S', 'passive')],
        right=[(['5', '6', '7', '8'], 'D', 'passive')],
        bottom=[('4', 'G', 'input')],
        keywords='pmos power switch',
    ),
    symbol(
        'MMBZ9V1ALT1G',
        'D',
        'onsemi dual common-anode 9.1 V Zener, SOT-23. Pins 1 and 2 with pin 3 '
        'open form a bidirectional clamp',
        'https://www.onsemi.com/download/data-sheet/pdf/mmbz5v6alt1-d.pdf',
        'Package_TO_SOT_SMD:SOT-23',
        left=[('1', 'K1', 'passive')],
        right=[('2', 'K2', 'passive')],
        bottom=[('3', 'A', 'passive')],
        keywords='zener clamp bidirectional',
        tip_x=10.16,
    ),
    symbol(
        'ADP5071ACPZ',
        'U',
        'Analog Devices dual boost + inverting DC/DC, 2 A / 1 A switches, 4 x 4 mm '
        'LFCSP-20. Exposed pad 21 to AGND',
        'https://www.analog.com/media/en/technical-documentation/'
        'data-sheets/ADP5071.pdf',
        'Package_CSP:LFCSP-20-1EP_4x4mm_P0.5mm_EP2.5x2.5mm',
        # drawn for the Rails +-15V sheet: the pins on the input rail together
        # at the top left, so nothing has to cross that rail; COMP1 and COMP2
        # ten cells apart for their RC networks; on the right the inverting
        # channel reads SW2, FB2, VREF downward, the order its wires nest in
        left=[
            ('7', 'EN1', 'input'),
            ('15', 'PVIN1', 'power_in'),
            ('17', 'PVIN2', 'power_in'),
            ('16', 'PVINSYS', 'power_in'),
            ('9', 'EN2', 'input'),
            ('6', 'COMP1', 'passive'),
            ('10', 'COMP2', 'passive'),
            ('14', 'VREG', 'power_out'),
            ('3', 'SEQ', 'input'),
            ('8', 'SS', 'passive'),
            ('2', 'SYNC', 'input'),
            ('4', 'SLEW', 'input'),
        ],
        right=[
            ('1', 'INBK', 'passive'),
            ('20', 'SW1', 'passive'),
            ('5', 'FB1', 'input'),
            ('18', 'SW2', 'passive'),
            ('11', 'FB2', 'input'),
            ('12', 'VREF', 'power_out'),
        ],
        bottom=[
            ('13', 'AGND', 'power_in'),
            ('21', 'EP', 'passive'),
            ('19', 'PGND', 'power_in'),
        ],
        keywords='boost inverting dual switching regulator',
        # SEQ sits above SYNC and SLEW, so their ground wires never pass its tip
        y_override={
            '7': 25.4,
            '15': 22.86,
            '17': 20.32,
            '16': 17.78,
            '9': 15.24,
            '6': 10.16,
            '10': -2.54,
            '14': -7.62,
            '3': -10.16,
            '8': -15.24,
            '2': -17.78,
            '4': -20.32,
            '1': 20.32,
            '20': 17.78,
            '5': 15.24,
            '18': -5.08,
            '11': -7.62,
            '12': -10.16,
        },
        tip_x=15.24,
    ),
    symbol(
        'TPS62822DLCR',
        'U',
        'TI 2 A synchronous buck, 2.4-5.5 V in, 2.2 MHz, adjustable, VSON-HR-8 '
        '1.5 x 2 mm',
        'https://www.ti.com/lit/ds/symlink/tps62822.pdf',
        'Package_SON:Texas_VSON-HR-8_1.5x2mm_P0.5mm',
        left=[('7', 'VIN', 'power_in'), ('1', 'EN', 'input')],
        right=[
            ('6', 'SW', 'power_out'),
            ('2', 'FB', 'input'),
            ('8', 'PG', 'open_collector'),
            ('4', 'NC', 'no_connect'),
        ],
        bottom=[('3', 'AGND', 'power_in'), ('5', 'PGND', 'power_in')],
        keywords='buck regulator',
        tip_x=10.16,
    ),
    symbol(
        'CYPD3177-24LQXQ',
        'U',
        'Infineon EZ-PD BCR USB PD sink controller, resistor-set voltage and '
        'current, QFN-24 4 x 4 mm',
        'https://www.infineon.com/dgdl/Infineon-EZ-PD_BCR_Datasheet_USB_Type-C_Port_Controller_'
        'for_Power_Sinks-DataSheet-v03_00-EN.pdf?fileId=8ac78c8c7d0d8da4017d0ee7ce9d70ad',
        'Package_DFN_QFN:QFN-24-1EP_4x4mm_P0.5mm_EP2.75x2.75mm',
        # strap, FLIP and I2C pins on the left, each far enough apart for its resistors
        left=[
            ('15', 'CC1', 'bidirectional'),
            ('14', 'CC2', 'bidirectional'),
            ('17', 'D+', 'bidirectional'),
            ('16', 'D-', 'bidirectional'),
            ('1', 'VBUS_MIN', 'input'),
            ('2', 'VBUS_MAX', 'input'),
            ('5', 'ISNK_COARSE', 'input'),
            ('6', 'ISNK_FINE', 'input'),
            ('10', 'FLIP', 'open_collector'),
            ('12', 'HPI_SDA', 'bidirectional'),
            ('13', 'HPI_SCL', 'bidirectional'),
        ],
        right=[
            ('3', 'VBUS_FET_EN', 'output'),
            ('11', 'VDC_OUT', 'input'),
            ('4', 'SAFE_PWR_EN', 'output'),
            ('9', 'FAULT', 'output'),
            ('7', 'HPI_INT', 'output'),
            ('8', 'GPIO_1', 'bidirectional'),
            ('20', 'DNU1', 'passive'),
            ('21', 'DNU2', 'passive'),
        ],
        top=[
            ('18', 'VBUS_IN', 'power_in'),
            ('23', 'VDDD', 'power_out'),
            ('24', 'VCCD', 'power_out'),
        ],
        bottom=[('19', 'GND', 'power_in'), ('22', 'VSS', 'power_in'), ('25', 'EPAD', 'power_in')],
        keywords='usb pd sink trigger',
        # tip_x = half width + GRID, as symbol() reads it
        tip_x=17.78,
        pin_length=2 * GRID,
        half_height_min=43.18,
        y_override={
            '15': 35.56, '14': 33.02, '17': 30.48, '16': 27.94, '1': 22.86, '2': 10.16,
            '5': -2.54, '6': -7.62, '10': -15.24, '12': -25.4, '13': -35.56,
            '3': 25.4, '11': 20.32, '4': 5.08, '9': 0, '7': -5.08, '8': -10.16,
            '20': -20.32, '21': -25.4,
        },
    ),
    symbol(
        'TPS25200DRVR',
        'U',
        'TI 5 V eFuse with 5.4 V output clamp, 7.6 V cut-off and set current limit, '
        'WSON-6 2 x 2 mm',
        'https://www.ti.com/lit/ds/symlink/tps25200.pdf',
        'Package_SON:WSON-6-1EP_2x2mm_P0.65mm_EP1x1.6mm',
        left=[('6', 'IN', 'power_in'), ('4', 'EN', 'input')],
        right=[
            ('1', 'OUT', 'power_out'),
            ('2', 'ILIM', 'passive'),
            ('3', '~{FAULT}', 'open_collector'),
        ],
        bottom=[('5', 'GND', 'power_in'), ('7', 'PAD', 'power_in')],
        keywords='efuse overvoltage clamp current limit',
        tip_x=10.16,
        # EN sits well below IN: its pull-up hangs between the two
        y_override={'6': 5.08, '4': -5.08, '1': 5.08, '2': 0, '3': -5.08},
        half_height_min=12.7,
    ),
    symbol(
        'TPS2116DRLR',
        'U',
        'TI 2-channel power mux, 1.6-5.5 V, 2.5 A, automatic priority or manual, '
        'SOT-583-8',
        'https://www.ti.com/lit/ds/symlink/tps2116.pdf',
        'Package_TO_SOT_SMD:SOT-583-8',
        left=[
            ('3', 'VIN1', 'power_in'),
            ('5', 'MODE', 'input'),
            ('4', 'PR1', 'input'),
            ('6', 'VIN2', 'power_in'),
        ],
        right=[(['2', '7'], 'VOUT', 'power_out'), ('8', 'ST', 'open_collector')],
        bottom=[('1', 'GND', 'power_in')],
        keywords='power mux priority',
    ),
    symbol(
        'AD5453WBCPZ',
        'U',
        'Analog Devices 14-bit current-output multiplying DAC, SPI, 3 x 3 mm '
        'LFCSP-8 (CP-8-3). VREF and RFB limited to +/-12 V',
        'https://www.analog.com/media/en/technical-documentation/'
        'data-sheets/AD5450_5451_5452_5453.pdf',
        'Package_SON:VSON-8-1EP_3x3mm_P0.65mm_EP1.65x2.4mm',
        left=[
            ('7', 'VREF', 'input'),
            ('5', '~{SYNC}', 'input'),
            ('3', 'SCLK', 'input'),
            ('4', 'SDIN', 'input'),
        ],
        right=[('1', 'IOUT1', 'output'), ('8', 'RFB', 'passive')],
        top=[('6', 'VDD', 'power_in')],
        bottom=[('2', 'GND', 'power_in'), ('9', 'EP', 'passive')],
        keywords='mdac dac multiplying',
    ),
    symbol(
        'TPD4E05U06DQAR',
        'U',
        'TI 4-channel 5.5 V ESD clamp, 0.5 pF, USON-10 2.5 x 1 mm. Each I/O clamps '
        'to GND',
        'https://www.ti.com/lit/ds/symlink/tpd4e05u06.pdf',
        'Package_SON:USON-10_2.5x1.0mm_P0.5mm',
        left=[
            ('1', 'IO1', 'passive'),
            ('2', 'IO2', 'passive'),
            ('4', 'IO3', 'passive'),
            ('5', 'IO4', 'passive'),
        ],
        right=[
            ('10', 'NC', 'no_connect'),
            ('9', 'NC', 'no_connect'),
            ('7', 'NC', 'no_connect'),
            ('6', 'NC', 'no_connect'),
        ],
        bottom=[(['3', '8'], 'GND', 'passive')],
        keywords='esd tvs',
        tip_x=10.16,
    ),
    split_clamp(
        'SP3422-04UTG',
        'U',
        'Littelfuse 4-channel 5 V ESD clamp, 0.2 pF, +22/-10 kV IEC contact, 1 uA max '
        'leakage at 5 V, DFN-5 1.0 x 0.6 mm. Each I/O clamps to GND; one unit per I/O, '
        'ground on unit E',
        'https://www.littelfuse.com/assetdocs/littelfuse-tvs-diode-array-sp3422-datasheet'
        '?assetguid=21918f04-36bb-469b-8a84-152f9e3b0285',
        'cryocooler:Littelfuse_DFN-5_1.0x0.6mm_P0.35mm',
        (('1', 'IO1'), ('3', 'IO2'), ('4', 'IO3'), ('5', 'IO4')),
        '2',
    ),
    symbol(
        'NUF6401MNT1G',
        'U',
        'onsemi 6-channel C-R-C EMI filter with ESD clamps: 100 ohm, 17 pF each side, '
        '5 V, +/-15 kV IEC contact, DFN12 3.0 x 1.35 mm. Channels 1-12, 2-11, 3-10, '
        '4-9, 5-8, 6-7',
        'https://www.onsemi.com/pdf/datasheet/nuf6401-d.pdf',
        'cryocooler:OnSemi_DFN-12-1EP_506AD',
        left=[(str(pin), f'CH{pin}', 'passive') for pin in range(1, 7)],
        right=[(str(13 - pin), f'CH{pin}', 'passive') for pin in range(1, 7)],
        bottom=[('13', 'GND', 'passive')],
        keywords='emi filter esd tvs',
        tip_x=10.16,
        half_height_min=7.62,
    ),
    # IMU board (imu/): pin numbers and functions from DS12814 Table 1
    symbol(
        'LSM6DSOXTR',
        'U',
        'ST iNEMO 6-axis IMU (3D accelerometer + 3D gyroscope), SPI/I2C/I3C, '
        'VDD 1.71-3.6 V, VDDIO 1.62-3.6 V, LGA-14L 2.5 x 3.0 x 0.83 mm',
        'https://www.st.com/resource/en/datasheet/lsm6dsox.pdf',
        'Package_LGA:LGA-14_3x2.5mm_P0.5mm_LayoutBorder3x4y',
        left=[
            ('12', '~{CS}', 'input'),
            ('13', 'SPC', 'input'),
            ('14', 'SDI', 'input'),
            ('1', 'SDO', 'tri_state'),
            ('10', 'OCS_Aux', 'passive'),
            ('11', 'SDO_Aux', 'passive'),
        ],
        right=[('4', 'INT1', 'output'), ('9', 'INT2', 'output')],
        top=[('8', 'VDD', 'power_in'), ('5', 'VDDIO', 'power_in')],
        bottom=[
            ('2', 'SDx', 'passive'),
            ('3', 'SCx', 'passive'),
            (['6', '7'], 'GND', 'power_in'),
        ],
        keywords='imu accelerometer gyroscope',
        half_height_min=15.24,
    ),
    symbol(
        'APGB0607G22R23C',
        'D',
        'Kingbright green/red bi-colour LED, independent dies, 0.65 x 0.65 x 0.25 mm. '
        'Green VF 2.85 V typ / 3.3 V max, red 1.95 V / 2.3 V max at 5 mA; 10 mA max, VR 5 V',
        'https://www.kingbrightusa.com/images/catalog/SPEC/APGB0607G22R23C.pdf',
        'cryocooler:LED_Kingbright_APGB0607',
        left=[('1', 'GA', 'passive'), ('4', 'RA', 'passive')],
        right=[('2', 'GK', 'passive'), ('3', 'RK', 'passive')],
        keywords='led bicolor red green',
        tip_x=7.62,
    ),
    # the same LED drawn for dies wired back to back (one net on GA and RK, the
    # other on RA and GK): each pair shares a side, so no wire loops round it
    symbol(
        'APGB0607G22R23C_AP',
        'D',
        'Kingbright green/red bi-colour LED, independent dies, 0.65 x 0.65 x 0.25 mm. '
        'Green VF 2.85 V typ / 3.3 V max, red 1.95 V / 2.3 V max at 5 mA; 10 mA max, VR 5 V',
        'https://www.kingbrightusa.com/images/catalog/SPEC/APGB0607G22R23C.pdf',
        'cryocooler:LED_Kingbright_APGB0607',
        left=[('4', 'RA', 'passive'), ('2', 'GK', 'passive')],
        right=[('1', 'GA', 'passive'), ('3', 'RK', 'passive')],
        keywords='led bicolor red green',
        tip_x=7.62,
    ),
    # OPA2991 in DSG: the TLV9062xDSG pinout (A 1-3, B 5-7, V- 4, V+ 8, pad 9)
    stock_copy(
        'Amplifier_Operational',
        'TLV9062xDSG',
        'OPA2991IDSG',
        {
            'Value': 'OPA2991IDSGR',
            'Footprint': 'cryocooler:TI_DSG0008A_WSON-8-1EP_2x2mm_P0.5mm_EP0.9x1.6mm',
            'Datasheet': 'https://www.ti.com/lit/ds/symlink/opa2991.pdf',
            'Description': 'TI dual 40 V rail-to-rail input/output op amp, 4.5 MHz, 10 pA bias, '
            'WSON-8 2 x 2 mm, thermal pad to V-',
        },
    ),
    # TSB582 in DFN8 3x3: the standard dual pinout (ST DS13378 Fig. 1: 1 Out1, 2 In1-,
    # 3 In1+, 4 VCC-, 5 In2+, 6 In2-, 7 Out2, 8 VCC+, exposed pad floating or VCC-)
    stock_copy(
        'Amplifier_Operational',
        'TLV9062xDSG',
        'TSB582IQ2',
        {
            'Value': 'TSB582IQ2T',
            'Footprint': 'Package_DFN_QFN:DFN-8-1EP_3x3mm_P0.65mm_EP1.55x2.4mm',
            'Datasheet': 'https://www.st.com/resource/en/datasheet/tsb582.pdf',
            'Description': 'ST dual 36 V op amp with 150 mA min output current, inputs to the '
            'negative rail, rail-to-rail output, current limit and thermal shutdown, 3 MHz, '
            'DFN8 3 x 3 mm; at least 22 nF at the supply pin',
        },
    ),
    # OPA4990 in RUC: the TLV9004xRUCR pinout (TI SBOS933 Table 5-5: A 1/2/14, B 4/5/6,
    # C 9/8/7, D 11/12/13, V+ 3, V- 10)
    stock_copy(
        'Amplifier_Operational',
        'TLV9004xRUCR',
        'OPA4990IRUC',
        {
            'Value': 'OPA4990IRUCR',
            'Footprint': 'Package_DFN_QFN:Texas_S-PX2QFN-14',
            'Datasheet': 'https://www.ti.com/lit/ds/symlink/opa4990.pdf',
            'Description': 'TI quad 40 V rail-to-rail input/output op amp, 1.1 MHz, 10 pA bias, '
            'inputs rated for differential voltages up to the supply, X2QFN-14 2 x 2 mm',
        },
    ),
    symbol(
        'SN74LVC1G125DRY',
        'U',
        'TI single 3-state buffer, 1.65-5.5 V, output off while OE is high (ten 5.3 ns, '
        'tdis 5 ns max at 3.3 V), SON-6 DRY 1.45 x 1.0 mm. Pin 5 is not connected',
        'https://www.ti.com/lit/ds/symlink/sn74lvc1g125.pdf',
        'Package_SON:Texas_USON-6_1x1.45mm_P0.5mm_SMD',
        left=[('2', 'A', 'input')],
        right=[('4', 'Y', 'tri_state'), ('5', 'NC', 'no_connect')],
        top=[('6', 'VCC', 'power_in')],
        bottom=[('1', '~{OE}', 'input'), ('3', 'GND', 'power_in')],
        keywords='buffer tri-state',
    ),
    stock_copy(
        'Interface',
        'AD9833xRM',
        'AD9837BCPZ',
        {
            'Value': 'AD9837BCPZ',
            'Footprint': 'Package_CSP:LFCSP-WD-10-1EP_3x3mm_P0.5mm_EP1.64x2.38mm',
            'Datasheet': 'https://www.analog.com/media/en/technical-documentation/data-sheets/AD9837.pdf',
            'Description': 'Analog Devices programmable waveform generator, 28-bit, 16 MHz MCLK (B grade), '
            '2.3-5.5 V, AD9833 register set and pin numbers, LFCSP-WD-10 3 x 3 mm with exposed pad to ground',
        },
        extra_pins=[('9', '11', 'EP', 0, -12.7, 90)],
    ),
    symbol(
        'TPD1E05U06DPYR',
        'U',
        'TI 1-channel 5.5 V ESD clamp, 0.42 pF, DPY 0.6 x 1 mm',
        'https://www.ti.com/lit/ds/symlink/tpd1e05u06.pdf',
        'Package_SON:Texas_DPY0002A_0.6x1mm_P0.65mm',
        left=[('1', 'IO', 'passive')],
        bottom=[('2', 'GND', 'passive')],
        keywords='esd tvs',
        tip_x=7.62,
    ),
    # ── rev 5 universal I/O ──────────────────────────────────────────────
    symbol(
        'OPA593DNT',
        'U',
        'TI 85 V, 250 mA power op amp with output disable (high impedance), current limit '
        'set by a resistor on ILIMIT, open-drain over-current and thermal flags, input '
        'common mode from V- to V+ - 3.5 V, WSON-12 4 x 4 mm (DNT). E/D is enabled when '
        'open: pull it to E/D COM to power up disabled. Thermal pad is V-',
        'https://www.ti.com/lit/ds/symlink/opa593.pdf',
        'Package_SON:WSON-12-1EP_4x4mm_P0.5mm_EP2.6x3mm',
        left=[
            ('3', '-IN', 'input'),
            ('4', '+IN', 'input'),
            ('12', 'E/D', 'input'),
            ('11', 'ILIMIT', 'passive'),
            ('1', 'E/D_COM', 'passive'),
        ],
        right=[
            ('9', 'OUT', 'output'),
            ('7', '~{IFLAG}', 'open_collector'),
            ('8', '~{TFLAG}', 'open_collector'),
            ('2', 'NC', 'no_connect'),
            ('5', 'NC', 'no_connect'),
        ],
        top=[('10', 'V+', 'power_in')],
        bottom=[('6', 'V-', 'power_in'), ('13', 'EP', 'passive')],
        keywords='power op amp enable current limit',
    ),
    symbol(
        'DAC60508ZRTE',
        'U',
        'TI 8-channel 12-bit SPI DAC, internal 2.5 V reference, outputs reset to zero scale '
        '(Z variant), SDI latched on SCLK falling edges, SDO high impedance while CS is high, '
        '2.7-5.5 V, WQFN-16 3 x 3 mm (RTE). On 3.3 V the reference divider must be on '
        '(REFDIV-EN = 1, gain 2) for a 0-2.5 V span',
        'https://www.ti.com/lit/ds/symlink/dac60508.pdf',
        'Package_DFN_QFN:Texas_RTE0016D_WQFN-16-1EP_3x3mm_P0.5mm_EP0.8x0.8mm',
        left=[
            ('13', 'SCLK', 'input'),
            ('14', 'SDI', 'input'),
            ('15', 'SDO', 'tri_state'),
            ('12', '~{CS}', 'input'),
            ('1', 'REF', 'passive'),
        ],
        right=[
            ('2', 'OUT0', 'output'),
            ('3', 'OUT1', 'output'),
            ('4', 'OUT2', 'output'),
            ('5', 'OUT3', 'output'),
            ('8', 'OUT4', 'output'),
            ('9', 'OUT5', 'output'),
            ('10', 'OUT6', 'output'),
            ('11', 'OUT7', 'output'),
        ],
        top=[('7', 'VDD', 'power_in'), ('16', 'VIO', 'power_in')],
        bottom=[('6', 'GND', 'power_in'), ('17', 'EP', 'passive')],
        keywords='dac spi 8 channel',
    ),
    symbol(
        'ADS124S08IRHB',
        'U',
        'TI 24-bit delta-sigma ADC, 12 inputs + AINCOM, internal 2.5 V reference, SPI mode 1, '
        'DOUT high impedance while CS is high, VQFN-32 5 x 5 mm (RHB). On a single supply '
        'ground-referenced inputs need the PGA bypassed. Thermal pad to AVSS',
        'https://www.ti.com/lit/ds/symlink/ads124s08.pdf',
        'Package_DFN_QFN:Texas_RHB0032M_VQFN-32-1EP_5x5mm_P0.5mm_EP2.1x2.1mm',
        left=[
            ('7', 'AIN0', 'passive'),
            ('6', 'AIN1', 'passive'),
            ('5', 'AIN2', 'passive'),
            ('4', 'AIN3', 'passive'),
            ('3', 'AIN4', 'passive'),
            ('2', 'AIN5', 'passive'),
            ('32', 'AIN6', 'passive'),
            ('31', 'AIN7', 'passive'),
            ('22', 'AIN8', 'passive'),
            ('21', 'AIN9', 'passive'),
            ('20', 'AIN10', 'passive'),
            ('19', 'AIN11', 'passive'),
            ('30', 'REFP0', 'passive'),
            ('29', 'REFN0', 'passive'),
            # last on the side, a row apart, so its ground drops straight down
            None,
            ('1', 'AINCOM', 'passive'),
            # rows kept clear for the ground pins' names along the bottom
            None,
            None,
        ],
        right=[
            ('18', '~{RESET}', 'input'),
            ('11', 'SCLK', 'input'),
            ('10', 'DIN', 'input'),
            ('12', 'DOUT', 'tri_state'),
            ('9', '~{CS}', 'input'),
            ('13', '~{DRDY}', 'output'),
            ('23', 'REFOUT', 'passive'),
            ('24', 'REFCOM', 'passive'),
            ('17', 'CLK', 'input'),
            ('8', 'START', 'input'),
            ('25', 'NC', 'no_connect'),
        ],
        top=[
            ('26', 'AVDD', 'power_in'),
            ('16', 'DVDD', 'power_in'),
            ('15', 'IOVDD', 'power_in'),
        ],
        bottom=[
            ('27', 'AVSS', 'power_in'),
            ('28', 'AVSS-SW', 'passive'),
            ('14', 'DGND', 'power_in'),
            ('33', 'EP', 'passive'),
        ],
        keywords='adc delta sigma 24 bit spi',
    ),
    symbol(
        'MCP23S17-E/ML',
        'U',
        'Microchip 16-bit SPI I/O expander, modes 0,0 and 1,1, 10 MHz, all pins inputs at '
        'reset, SO high impedance while CS is high, hardware address pins A2-A0 (IOCON.HAEN), INTA/INTB drawn open drain '
        '(IOCON.ODR must be set), '
        '1.8-5.5 V, QFN-28 6 x 6 mm (ML)',
        'https://ww1.microchip.com/downloads/en/DeviceDoc/20001952C.pdf',
        'Package_DFN_QFN:QFN-28-1EP_6x6mm_P0.65mm_EP4.25x4.25mm',
        left=[
            ('8', 'SCK', 'input'),
            ('9', 'SI', 'input'),
            ('10', 'SO', 'tri_state'),
            ('7', '~{CS}', 'input'),
            ('14', '~{RESET}', 'input'),
            # room above A0 for a supply symbol when the address bit is high
            None,
            None,
            None,
            ('11', 'A0', 'input'),
            None,
            None,
            ('12', 'A1', 'input'),
            None,
            None,
            ('13', 'A2', 'input'),
            None,
            None,
            ('16', 'INTA', 'open_collector'),
            ('15', 'INTB', 'open_collector'),
        ],
        right=[
            ('17', 'GPA0', 'bidirectional'),
            ('18', 'GPA1', 'bidirectional'),
            ('19', 'GPA2', 'bidirectional'),
            ('20', 'GPA3', 'bidirectional'),
            ('21', 'GPA4', 'bidirectional'),
            ('22', 'GPA5', 'bidirectional'),
            ('23', 'GPA6', 'bidirectional'),
            ('24', 'GPA7', 'bidirectional'),
            ('25', 'GPB0', 'bidirectional'),
            ('26', 'GPB1', 'bidirectional'),
            ('27', 'GPB2', 'bidirectional'),
            ('28', 'GPB3', 'bidirectional'),
            ('1', 'GPB4', 'bidirectional'),
            ('2', 'GPB5', 'bidirectional'),
            ('3', 'GPB6', 'bidirectional'),
            ('4', 'GPB7', 'bidirectional'),
        ],
        top=[('5', 'VDD', 'power_in')],
        bottom=[('6', 'VSS', 'power_in'), ('29', 'EP', 'passive')],
        keywords='io expander spi 16 bit',
    ),
    symbol(
        'TMUX1111RSV',
        'U',
        'TI quad SPST analog switch, 1.08-5.5 V, closed while SEL is low, 3.7 ohm, '
        '0.05 nA off leakage, UQFN-16 1.8 x 2.6 mm (RSV). Signals stay within the supply',
        'https://www.ti.com/lit/ds/symlink/tmux1111.pdf',
        'Package_DFN_QFN:UQFN-16_1.8x2.6mm_P0.4mm',
        left=[
            ('1', 'S1', 'passive'),
            ('12', 'S2', 'passive'),
            ('9', 'S3', 'passive'),
            ('4', 'S4', 'passive'),
            None,
            # eight cells apart: each select carries its own pull-down
            ('15', '~{SEL1}', 'input'),
            None,
            None,
            None,
            ('14', '~{SEL2}', 'input'),
            None,
            None,
            None,
            ('7', '~{SEL3}', 'input'),
            None,
            None,
            None,
            ('6', '~{SEL4}', 'input'),
        ],
        right=[
            ('16', 'D1', 'passive'),
            ('13', 'D2', 'passive'),
            ('8', 'D3', 'passive'),
            ('5', 'D4', 'passive'),
            ('2', 'NC', 'no_connect'),
            ('10', 'NC', 'no_connect'),
        ],
        top=[('11', 'VDD', 'power_in')],
        bottom=[('3', 'GND', 'power_in')],
        keywords='analog switch spst quad',
    ),
    symbol(
        'TMUX7412FRRP',
        'U',
        'TI quad SPST fault-protected analog switch, 8-44 V single supply, closed while SEL '
        'is high, source pins survive +-60 V powered or not and open when they pass the '
        'supply, WQFN-16 4 x 4 mm (RRP). Drain pins are not protected',
        'https://www.ti.com/lit/ds/symlink/tmux7411f.pdf',
        'Package_DFN_QFN:Texas_RUM0016A_WQFN-16-1EP_4x4mm_P0.65mm_EP2.6x2.6mm',
        left=[
            ('1', 'S1', 'passive'),
            ('12', 'S2', 'passive'),
            ('9', 'S3', 'passive'),
            ('4', 'S4', 'passive'),
            None,
            # eight cells apart: each select carries its own pull-down
            ('15', 'SEL1', 'input'),
            None,
            None,
            None,
            ('14', 'SEL2', 'input'),
            None,
            None,
            None,
            ('7', 'SEL3', 'input'),
            None,
            None,
            None,
            ('6', 'SEL4', 'input'),
            # room under the last select for the bottom pins' names
            None,
            None,
        ],
        right=[
            ('16', 'D1', 'passive'),
            None,
            None,
            ('13', 'D2', 'passive'),
            None,
            None,
            ('8', 'D3', 'passive'),
            None,
            None,
            ('5', 'D4', 'passive'),
            None,
            ('10', '~{FF}', 'open_collector'),
        ],
        top=[('11', 'VDD', 'power_in')],
        bottom=[
            ('2', 'VSS', 'power_in'),
            ('3', 'GND', 'power_in'),
            ('17', 'EP', 'passive'),
        ],
        keywords='analog switch fault protected quad',
    ),
    # the same switch drawn for the output drivers: drains (from the op amps)
    # and selects on the left, source pins (to the connectors) and the fault
    # flag on the right
    symbol(
        'TMUX7412FRRP_DRV',
        'U',
        'TI quad SPST fault-protected analog switch, 8-44 V single supply, closed while SEL '
        'is high, source pins survive +-60 V powered or not and open when they pass the '
        'supply, WQFN-16 4 x 4 mm (RRP). Drain pins are not protected',
        'https://www.ti.com/lit/ds/symlink/tmux7411f.pdf',
        'Package_DFN_QFN:Texas_RUM0016A_WQFN-16-1EP_4x4mm_P0.65mm_EP2.6x2.6mm',
        left=[
            ('16', 'D1', 'passive'),
            None,
            None,
            ('13', 'D2', 'passive'),
            None,
            None,
            ('8', 'D3', 'passive'),
            None,
            None,
            ('5', 'D4', 'passive'),
            None,
            None,
            ('15', 'SEL1', 'input'),
            None,
            None,
            None,
            ('14', 'SEL2', 'input'),
            None,
            None,
            None,
            ('7', 'SEL3', 'input'),
            None,
            None,
            None,
            ('6', 'SEL4', 'input'),
        ],
        right=[
            ('1', 'S1', 'passive'),
            ('12', 'S2', 'passive'),
            ('9', 'S3', 'passive'),
            ('4', 'S4', 'passive'),
            None,
            None,
            None,
            ('10', '~{FF}', 'open_collector'),
        ],
        top=[('11', 'VDD', 'power_in')],
        bottom=[
            ('2', 'VSS', 'power_in'),
            ('3', 'GND', 'power_in'),
            ('17', 'EP', 'passive'),
        ],
        keywords='analog switch fault protected quad',
    ),
    symbol(
        'TPS26625DRC',
        'U',
        'TI 4.5-60 V eFuse with back-to-back FETs (reverse current blocking), current limit '
        '25-880 mA set by ILIM (I = 6.636 / R kohm), auto-retry, open-drain fault flag, '
        'SHDN pulled up inside (on when open), VSON-10 3 x 3 mm (DRC). PowerPAD to RTN',
        'https://www.ti.com/lit/ds/symlink/tps2662.pdf',
        'Package_SON:Texas_DRC0010J',
        left=[
            ('1', 'IN', 'passive'),
            None,
            None,
            ('2', 'UVLO', 'input'),
            ('4', '~{SHDN}', 'input'),
            ('3', 'OVP', 'input'),
        ],
        right=[
            ('10', 'OUT', 'passive'),
            ('9', '~{FLT}', 'open_collector'),
            ('8', 'dVdT', 'passive'),
            ('7', 'ILIM', 'passive'),
        ],
        bottom=[
            ('5', 'RTN', 'passive'),
            ('6', 'GND', 'power_in'),
            ('11', 'EP', 'passive'),
        ],
        keywords='efuse load switch current limit',
    ),
    symbol(
        'TVS1800DRV',
        'D',
        'TI 18 V flat-clamp surge diode: 24.7 V max clamp at 40 A (8/20 us), IEC 61000-4-2 '
        '+-18 kV contact, 13 nA max leakage at 18 V, WSON-6 2 x 2 mm (DRV)',
        'https://www.ti.com/lit/ds/symlink/tvs1800.pdf',
        'Package_SON:WSON-6-1EP_2x2mm_P0.65mm_EP1x1.6mm',
        left=[(['4', '5', '6'], 'IN', 'passive')],
        bottom=[(['1', '2', '3', '7'], 'GND', 'passive')],
        keywords='tvs surge clamp',
        tip_x=7.62,
    ),
    symbol(
        'SN74LVC1G3157DSF',
        'U',
        'TI single SPDT analog switch, 1.65-5.5 V, A to B1 while S is low and to B2 while S '
        'is high, break before make, SON-6 1 x 1 mm (DSF)',
        'https://www.ti.com/lit/ds/symlink/sn74lvc1g3157.pdf',
        'cryocooler:Texas_DSF0006A_X2SON-6_1x1mm_P0.35mm',
        left=[('1', 'B2', 'passive'), ('6', 'S', 'input'), ('3', 'B1', 'passive')],
        right=[('4', 'A', 'passive')],
        top=[('5', 'VCC', 'power_in')],
        bottom=[('2', 'GND', 'power_in')],
        keywords='analog switch spdt',
    ),
    symbol(
        'ISOW7841A',
        'U',
        'TI reinforced quad digital isolator (3 forward, 1 reverse) with an integrated '
        'isolated DC-DC converter, SOIC-16 wide (DWE). One supply pin: VCC feeds the '
        'converter and sets the logic levels (VIH = 0.7 x VCC). VISO = 5 V with SEL tied '
        'to VISO: 40 mA from VCC = 3.3 V, 130 mA from 5 V. No F suffix: outputs go high '
        'when an input is lost',
        'https://www.ti.com/lit/ds/symlink/isow7841a-q1.pdf',
        'Package_SO:SOIC-16W_7.5x10.3mm_P1.27mm',
        # a blank row on each side keeps the signal names clear of the
        # supply pins' names along the top
        # two blank rows on each side keep the signal names clear of the
        # supply pins' names along the top
        left=[
            None,
            None,
            ('3', 'INA', 'input'),
            ('4', 'INB', 'input'),
            ('5', 'INC', 'input'),
            ('6', 'OUTD', 'output'),
            ('7', 'NC', 'no_connect'),
        ],
        right=[
            None,
            None,
            ('14', 'OUTA', 'output'),
            ('13', 'OUTB', 'output'),
            ('12', 'OUTC', 'output'),
            ('11', 'IND', 'input'),
        ],
        top=[('1', 'VCC', 'power_in'), ('16', 'VISO', 'power_out'), ('10', 'SEL', 'input')],
        bottom=[(['2', '8'], 'GND1', 'power_in'), (['9', '15'], 'GND2', 'power_in')],
        keywords='isolator isolated dc-dc spi',
    ),
    # ── rev 5: the LT3097 as its two single regulators ──
    symbol(
        'LT3045DD',
        'U',
        'Analog Devices 20 V, 500 mA positive ultra-low noise LDO with power good, VOUT = '
        '100 uA x RSET (0-15 V), 10-lead DFN 3 x 3 mm (DD). EN/UV to IN and ILIM to GND '
        'when unused; PG pulls low while PGFB is under 300 mV. Exposed pad 11 is GND',
        'https://www.analog.com/media/en/technical-documentation/data-sheets/lt3045.pdf',
        'Package_DFN_QFN:DFN-10-1EP_3x3mm_P0.5mm_EP1.65x2.38mm',
        left=[(['1', '2'], 'IN', 'power_in'), ('3', 'EN/UV', 'input')],
        right=[
            ('10', 'OUT', 'power_out'),
            ('9', 'OUTS', 'input'),
            ('6', 'PGFB', 'input'),
            ('4', 'PG', 'open_collector'),
            ('7', 'SET', 'passive'),
        ],
        bottom=[('5', 'ILIM', 'passive'), (['8', '11'], 'GND', 'power_in')],
        keywords='ldo low noise power good positive',
        y_override={
            '1': 10.16, '3': 7.62,
            '10': 10.16, '9': 7.62, '6': 2.54, '4': -2.54, '7': -12.7,
        },
    ),
    symbol(
        'LT3094DD',
        'U',
        'Analog Devices -20 V, 500 mA negative ultra-low noise LDO with power good, VOUT = '
        '-100 uA x RSET, 12-lead DFN 3 x 3 mm (DD). EN/UV to IN and ILIM to GND when unused, '
        'VIOC floats; PG pulls low while PGFB is between 0 V and -300 mV. Exposed pad 13 '
        'is IN (the negative input), not ground',
        'https://www.analog.com/media/en/technical-documentation/data-sheets/lt3094.pdf',
        'Package_DFN_QFN:DFN-12-1EP_3x3mm_P0.45mm_EP1.65x2.38mm',
        left=[(['1', '2', '13'], 'IN', 'power_in'), ('3', 'EN/UV', 'input')],
        right=[
            (['11', '12'], 'OUT', 'power_out'),
            ('10', 'OUTS', 'input'),
            ('5', 'PGFB', 'input'),
            ('4', 'PG', 'open_collector'),
            ('8', 'SET', 'passive'),
            None,
        ],
        bottom=[
            ('7', 'VIOC', 'no_connect'),
            ('6', 'ILIM', 'passive'),
            ('9', 'GND', 'power_in'),
            None,
        ],
        keywords='ldo low noise power good negative',
        y_override={
            '1': 10.16, '3': 7.62,
            '11': 10.16, '10': 7.62, '5': 2.54, '4': -2.54, '8': -12.7,
        },
    ),
    symbol(
        'ATX12V_2x2',
        'J',
        'Molex Mini-Fit Jr 2 x 2 right-angle header wired as the ATX 12 V (CPU) connector: '
        'circuits 1 and 2 ground, 3 and 4 +12 V; 9 A per circuit',
        'https://www.molex.com/pdm_docs/sd/039300020_sd.pdf',
        'Connector_Molex:Molex_Mini-Fit_Jr_5569-04A2_2x02_P4.20mm_Horizontal',
        right=[(['3', '4'], '+12V', 'passive'), (['1', '2'], 'COM', 'passive')],
        keywords='atx 12v mini-fit power input',
        tip_x=7.62,
    ),
    # ── rev 5 expansion: RS-485 port, CAN clamp ──────────────────────────
    symbol(
        'SC16IS750IBS',
        'U',
        'NXP SPI to UART bridge with 64-byte FIFOs, SPI mode 0 only, 4 MHz max, SO '
        '3-state while CS is high, automatic RS-485 direction on RTS, open-drain IRQ, '
        '2.5 / 3.3 V, HVQFN24 4 x 4 mm (SOT616-3). I2C/SPI low selects SPI; pin 10 to '
        'VSS in SPI mode',
        'https://www.nxp.com/docs/en/data-sheet/SC16IS740_750_760.pdf',
        'Package_DFN_QFN:HVQFN-24-1EP_4x4mm_P0.5mm_EP2.6x2.6mm',
        left=[
            ('9', 'SCLK', 'input'),
            ('7', 'SI', 'input'),
            ('8', 'SO', 'tri_state'),
            ('6', '~{CS}', 'input'),
            ('1', '~{RESET}', 'input'),
            ('11', '~{IRQ}', 'open_collector'),
            ('2', 'XTAL1', 'input'),
            ('5', 'I2C/~{SPI}', 'input'),
        ],
        right=[
            ('24', 'RX', 'input'),
            ('23', 'TX', 'output'),
            ('21', '~{RTS}', 'output'),
            ('3', 'XTAL2', 'passive'),
            ('12', 'GPIO0', 'bidirectional'),
            ('13', 'GPIO1', 'bidirectional'),
            ('14', 'GPIO2', 'bidirectional'),
            ('15', 'GPIO3', 'bidirectional'),
            ('17', 'GPIO4', 'bidirectional'),
            ('18', 'GPIO5', 'bidirectional'),
            ('19', 'GPIO6', 'bidirectional'),
            ('20', 'GPIO7', 'bidirectional'),
            ('22', '~{CTS}', 'input'),
        ],
        top=[('4', 'VDD', 'power_in')],
        bottom=[('16', 'VSS', 'power_in'), ('10', 'VSS', 'passive'), ('25', 'EP', 'passive')],
        keywords='uart spi bridge rs485',
    ),
    symbol(
        'THVD2410DRB',
        'U',
        'TI 3-5.5 V half-duplex RS-485 transceiver, 500 kbps slew limited, +-70 V bus fault '
        'protection, +-12 kV IEC contact ESD, fail-safe receiver, VSON-8 3 x 3 mm (DRB). '
        'Thermal pad has no connection inside: tied to GND',
        'https://www.ti.com/lit/ds/symlink/thvd2410.pdf',
        'Package_SON:VSON-8-1EP_3x3mm_P0.65mm_EP1.65x2.4mm',
        left=[
            ('1', 'R', 'tri_state'),
            ('4', 'D', 'input'),
            ('3', 'DE', 'input'),
            ('2', '~{RE}', 'input'),
        ],
        right=[('6', 'A', 'bidirectional'), ('7', 'B', 'bidirectional')],
        top=[('8', 'VCC', 'power_in')],
        bottom=[('5', 'GND', 'power_in'), ('9', 'EP', 'passive')],
        keywords='rs485 transceiver',
    ),
    split_clamp(
        'ESD2CAN24DBZ',
        'D',
        'TI two-line bidirectional CAN bus ESD clamp, +-24 V working, 37 V clamp at 5.7 A, '
        '3 pF, SOT-23 (DBZ); one unit per bus line, ground on unit C',
        'https://www.ti.com/lit/ds/symlink/esd2can24-q1.pdf',
        'Package_TO_SOT_SMD:SOT-23',
        (('1', 'IO1'), ('2', 'IO2')),
        '3',
    ),
    # ESP32-S3-WROOM-2 with its pins grouped by what they drive on the root
    # sheet: reset and boot, the decoder's address and enable lines, IMU
    # interrupts, power control and the amplifier enable on the left; USB, SPI,
    # cooling, CAN, status and the compressor relay enable (its block sits
    # right of the module), AUX and the spare pins on the right
    from_stock(
        'RF_Module',
        'ESP32-S3-WROOM-2',
        'ESP32-S3-WROOM-2',
        'U',
        left=[
            '3', None, '27', None, None, None, None, None,
            '24', '15', '36', '26', '12', None, None, None, None, None, None,
            '38', '32', None,
            '39', '18', '37', None,
            '6',
        ],
        right=[
            '13', '14', None,
            '33', '34', '35', None,
            '17', '22', '8', '23', '11', '4', None,
            '10', '20', '31', '9', None,
            # no gap before the spares: the side keeps its 28 rows, so the pins
            # on the left stay where the circuits around them expect
            '5', '7', '19', '21',
            '16', '25', '28', '29', '30',
        ],
        top=['2'],
        bottom=[['1', '40', '41']],
        keywords='esp32 wifi bluetooth module',
    ),
    from_stock(
        'Oscillator',
        'ECS-2520MV-xxx-xx',
        'ECS-2520MV',
        'U',
        right=['3'],
        top=['1', '4', None, None],
        bottom=[None, None, '2', None],
        keywords='oscillator',
    ),
]


def main():
    text = (
        '(kicad_symbol_lib\n\t(version 20251024)\n\t(generator '
        '"cryocooler_gen")\n'
        '\t(generator_version "1.0")\n' + '\n'.join(SYMBOLS) + '\n)\n'
    )
    OUT.write_text(text)
    print('wrote', OUT)


if __name__ == '__main__':
    main()
