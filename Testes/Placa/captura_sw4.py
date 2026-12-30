"""Mede a SW4 (PB14, servos) ao longo do período de PWM, só lendo a RAM pelo ST-Link.

    python Testes/Placa/captura_sw4.py medir --segundos 20      captura e analisa
    python Testes/Placa/captura_sw4.py analisar captura.txt     refaz a análise
    python Testes/Placa/captura_sw4.py simular                  testa a conta sem a placa

Não grava, não reinicia e não liga saída. Para se houver um debug aberto ou se o .elf não for o
firmware da placa. Usa a metade do adcSwCycleBuf que a interrupção esta enchendo: ali as amostras
estão na ordem em que foram lidas. A outra metade já foi ordenada pela mediana.
"""
import argparse, csv, glob, os, random, re, struct, subprocess, sys, time
from collections import defaultdict
from statistics import median
import numpy as np

RAIZ = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
CLT = 'C:/ST/STM32CubeCLT_1.22.0/GNU-tools-for-STM32/bin/arm-none-eabi-'
STLINK = '37FF71064E573436403C1843'            # o da PDM, nunca o da Nucleo
PERIODO, PASSO, PRIMEIRO, SW4, CONV, OFF_ESPERA = 10000, 250, 450, 60, 20, 750
FOLGA = 5                                       # contagens: abaixo disso o capacitor não importa
PROTECAO = ['desligada', 'só avisa', 'protege']
ESTADO = ['normal', 'contando', 'aviso', 'cortada', 'bloqueada']


def instantes(ccr):
    """Início de cada conversão da SW4 que o firmware aceita: (ligada, desligada)."""
    todos = [(t + SW4) for t in range(200, PERIODO, PASSO)]
    on = [t for t in todos if t >= PRIMEIRO and t + CONV <= ccr]
    off = [t for t in todos if t >= ccr + OFF_ESPERA and t + CONV <= PERIODO]
    return on, off


def meias(palavras):
    return struct.unpack('<%dH' % (2 * len(palavras)), struct.pack('<%dI' % len(palavras), *palavras))


def ler(caminho):
    periodos, estados, fora = {}, [], defaultdict(int)
    ciclos = []
    for linha in open(caminho):
        p = linha.split()
        try:
            v = [int(x, 0) for x in p[1:]]
        except ValueError:
            fora['linha estragada'] += 1; continue
        if p[0] == 'E' and len(v) == 53:
            estados.append(v); continue
        if p[0] != 'P' or len(v) != 62:
            fora['linha estragada'] += 1; continue
        a, on, off, b, sw, ccr = v[:5], v[5:25], v[25:45], v[45:50], v[50:61], v[61]
        ca, cb = (struct.pack('<5I', *x) for x in (a, b))
        s = struct.pack('<11I', *sw)
        ciclo, perdidos = struct.unpack('<2I', s[36:44])
        ciclos.append((ciclo, perdidos))
        cheia = ca[18]
        nOn, nOff = ca[cheia * 8 + 3], ca[cheia * 8 + 7]
        if ca[18] != cb[18] or cb[cheia * 8 + 3] < nOn or cb[cheia * 8 + 7] < nOff:
            fora['período virou durante a leitura'] += 1; continue
        if ca[16 + cheia]:
            fora['seletor fora da posição 0'] += 1; continue
        tOn, tOff = instantes(ccr)
        if nOn > len(tOn) or nOff > len(tOff) or (nOff and nOn != len(tOn)):
            fora['duty mudou no período'] += 1; continue
        am = [(t, x, 1) for t, x in zip(tOn, meias(on)[:nOn])] + [(t, x, 0) for t, x in zip(tOff, meias(off)[:nOff])]
        inteiro = nOn == len(tOn)
        chave = ciclo + perdidos
        if chave in periodos and len(periodos[chave]['am']) >= len(am):
            fora['mesmo período lido de novo'] += 1; continue
        periodos[chave] = dict(am=am, ccr=ccr, inteiro=inteiro, last=struct.unpack('<4H', s[0:8])[3],
            filtered=struct.unpack('<4H', s[8:16])[3], valid=s[19], off=struct.unpack('<4H', s[20:28])[3],
            curto=s[32], overruns=perdidos)
    return periodos, estados, fora, ciclos


TAUS, MOTOR = np.geomspace(25, 2500, 100), np.geomspace(300, 30000, 26)
_bases = {}


def ajustar(t, v):
    """v = a + b*exp(-t/T) + c*exp(-t/tau): corrente do motor (T) e capacitor (tau, bem menor que T)."""
    chave = tuple(t)
    if chave not in _bases:
        x = t - t[0]; lista = []
        for tau in TAUS:
            for T in MOTOR[MOTOR > 2 * tau]:
                m = np.column_stack([np.ones_like(x), np.exp(-x / T), np.exp(-x / tau)])
                lista.append((tau, m, np.linalg.pinv(m)))
        _bases[chave] = ([l[0] for l in lista], np.array([l[1] for l in lista]), np.array([l[2] for l in lista]))
    taus, m, inv = _bases[chave]
    x = inv @ v
    erro = ((np.einsum('kij,kj->ki', m, x) - v) ** 2).sum(axis=1)
    k = int(erro.argmin())
    return float(erro[k]), taus[k], x[k]


def so_motor(t, v):
    """Maior desvio, em contagens, de uma curva que só tem a corrente do motor."""
    x = t - t[0]; melhor = None
    for T in np.geomspace(200, 50000, 300):
        m = np.column_stack([np.ones_like(x), np.exp(-x / T)])
        c = np.linalg.lstsq(m, v, rcond=None)[0]
        if T < 1500 and c[1] > FOLGA:
            continue                     # queda rápida no começo: pode ser um capacitor grande
        d = np.abs(m @ c - v)
        melhor = d if melhor is None or d.sum() < melhor.sum() else melhor
    return float(melhor.max())


def analisar(caminho, serie, rsense, mostrar=True):
    say = print if mostrar else (lambda *a, **k: None)
    periodos, estados, fora, ciclos = ler(caminho)
    if not periodos:
        say('Nenhum período aproveitado:', dict(fora)); return None
    ccr = max({p['ccr'] for p in periodos.values()}, key=[p['ccr'] for p in periodos.values()].count)
    usados = {k: p for k, p in periodos.items() if p['ccr'] == ccr}
    base = os.path.splitext(caminho)[0]
    with open(base + '.csv', 'w', newline='') as f:
        w = csv.writer(f, delimiter=';')
        w.writerow('periodo t_us fase contagens ccr ultimo_filtrado ultimo_nivel_desligada curto avisos'.split())
        for k, p in sorted(periodos.items()):
            for t, x, ph in p['am']:
                w.writerow([k, t, 'ligada' if ph else 'desligada', x, p['ccr'], p['filtered'], p['off'], p['curto'], p['overruns']])
    total = ciclos[-1][0] + ciclos[-1][1] - ciclos[0][0] - ciclos[0][1] + 1
    say('PWM da SW4: CCR %d de 9999. Períodos no tempo da captura: %d; aproveitados: %d; com outro duty: %d.'
        % (ccr, total, len(usados), len(periodos) - len(usados)))
    say('Descartados:', dict(fora) or 'nenhum')
    say('Períodos que o próprio firmware perdeu (overruns): %d' % (ciclos[-1][1] - ciclos[0][1]))
    if estados:
        e = estados[-1]; prot = struct.pack('<10I', *e[1:11]); cfg = struct.pack('<6I', *e[47:53])
        d = struct.pack('<32I', *e[11:43])
        vdda, temp = achar_vdda(d)
        say('VDDA %s | chip %s | proteção da PB14: %s, estado %s, avisos %d | PB12 %s'
            % (vdda, temp, PROTECAO[cfg[21]] if cfg[21] < 3 else '?', ESTADO[prot[0]] if prot[0] < 5 else '?',
               struct.unpack('<H', prot[4:6])[0], 'ligada' if e[46] >> 12 & 1 else 'desligada'))
    say('Aviso de curto na SW4 em %d de %d períodos.' % (sum(p['curto'] >> 3 & 1 for p in usados.values()), len(usados)))

    fases = defaultdict(list)
    for p in usados.values():
        for t, x, ph in p['am']: fases[(t, ph)].append(x)
    on = sorted(t for t, ph in fases if ph); off = sorted(t for t, ph in fases if not ph)
    r = dict(ccr=ccr, n=len(usados))
    if off:
        r['nivel_off'] = median(x for t in off for x in fases[(t, 0)])
        say('Nível com a saída desligada: mediana %d, máximo %d' % (r['nivel_off'], max(max(fases[(t, 0)]) for t in off)))
    if len(on) < 6:
        say('Poucas amostras com a saída ligada para analisar.'); return r
    v = np.array([np.mean(fases[(t, 1)]) for t in on]); t = np.array(on, float)
    jan, fim = median(v), median(v[-5:])
    r.update(janela=jan, final=fim)
    say('\nMEDIDO')
    say('  Janela do firmware (%d a %d us): mediana %.0f. Últimas 5 amostras: %.0f. Diferença: %+.0f contagens.'
        % (on[0], on[-1], jan, fim, jan - fim))
    if on[-1] < instantes(ccr)[0][-1]:
        say('  A captura só alcançou até %d us da fase ligada, que vai até %d us.' % (on[-1], ccr))
    say('  Primeiras amostras: ' + ', '.join('%d us = %.0f' % (a, b) for a, b in zip(on[:6], v[:6])))
    if not off:
        say('  Sem fase desligada: em 100% o capacitor não descarrega, então a constante de tempo não aparece.')
        grafico(base, fases, ccr, None); return r

    usar = t <= ccr
    inteiros = [[x for _, x, ph in p['am'] if ph] for p in usados.values() if p['inteiro']]
    inteiros = np.array([x for x in inteiros if len(x) == len(on)], float)
    rng = np.random.default_rng(1); sorteios = []
    for _ in range(80 if len(inteiros) >= 10 else 0):
        m = inteiros[rng.integers(0, len(inteiros), len(inteiros))].mean(axis=0)
        _, tau, x = ajustar(t[usar], m[usar]); sorteios.append((tau, x[2]))
    _, tau, x = ajustar(t[usar], v[usar])
    c0 = float(x[2])
    ruido = np.std([s[1] for s in sorteios]) if sorteios else 99
    cap = c0 * np.exp(-(t - t[0]) / tau)
    r['fit'] = (tau, c0)
    say('\nESTIMADO (corrente do motor + descarga do capacitor, as duas exponenciais)')
    # Exige sobra grande e bem maior que o ruído: a curva do motor tambem parece uma exponencial.
    dispersao = max(np.std(fases[(a, 1)]) / len(fases[(a, 1)]) ** .5 for a in on)
    simples = so_motor(t[usar], v[usar]) < max(1.0, 4 * dispersao)     # o capacitor não faz falta na conta
    if not simples and c0 > max(FOLGA, 4 * ruido) and 80 <= tau < 1500:
        lo, hi = np.percentile([s[0] for s in sorteios], [5, 95])
        r.update(tau=tau, C=tau * 1000 / (serie + rsense))
        say('  Constante de tempo: %.0f us (sorteios: %.0f a %.0f).' % (tau, lo, hi))
        say('  Sobra do capacitor na primeira amostra válida (%d us): %.0f contagens.' % (on[0], c0))
        lim = max(FOLGA, 0.01 * fim)
        bom = [a for a, b in zip(on, cap) if b <= lim]
        r['bom'] = bom[0] if bom else None
        r['efeito'] = median(v) - median(v - cap)
        say('  Efeito na mediana do firmware: %+.0f contagens. Leitura boa (sobra até %.0f) a partir de %s.'
            % (r['efeito'], lim, '%d us' % bom[0] if bom else 'nenhum ponto da janela'))
        say('\nSUPOSTO')
        say('  Capacitor: %.0f nF se ele descarrega por %g + %g ohms; %.0f nF se o RSENSE estiver no pino do ADC.'
            % (r['C'], serie, rsense, tau * 1000 / rsense))
    else:
        # Só da um limite se o capacitor chegou carregado: a sobra em 510 us teria de ser menor que a folga.
        r.update(tau=None, bom=None, efeito=None)
        if r['nivel_off'] < 500:
            say('  O sense não sobe com a saída desligada. O capacitor não carrega, e a descarga não aparece.')
        elif not simples and tau < 80 and c0 > 0:
            r.update(C_max=80 * 1000 / (serie + rsense), bom=on[1])
            say('  Capacitor pequeno demais para medir: até uns %.0f nF. Só a primeira amostra (%d us) sente, com %.0f contagens.'
                % (r['C_max'], on[0], c0))
        elif not simples:
            say('  A curva não separa o capacitor da corrente do motor (sobra %.0f, tempo %.0f us).' % (c0, tau))
        else:
            lim = max(FOLGA, 4 * dispersao)
            teto = on[0] / np.log((8190 if r['nivel_off'] >= 4000 else r['nivel_off']) / lim)
            r.update(C_max=teto * 1000 / (serie + rsense), bom=on[0], efeito=0.0)
            say('  Não dá para ver o capacitor: na primeira amostra válida (%d us) ele já descarregou.' % on[0])
            say('\nSUPOSTO')
            say('  Constante de tempo até uns %.0f us, ou capacitor até uns %.0f nF com %g + %g ohms.'
                % (teto, r['C_max'], serie, rsense))
    say('  Tempo de acomodação do sense do VND7004: não se separa do capacitor. Ele entra na sobra.')
    grafico(base, fases, ccr, (t, v - cap) if r.get('tau') else None)
    return r


def achar_vdda(d):
    """vref e temperatura sao floats do adcData; o deslocamento vem do .elf."""
    dv, dt = OFFSETS
    if dv is None: return '?', '?'
    return '%.2f V' % struct.unpack('<f', d[dv:dv + 4])[0], '%.0f C' % struct.unpack('<f', d[dt:dt + 4])[0]


OFFSETS = (None, None)


def grafico(base, fases, ccr, sem_cap):
    import matplotlib; matplotlib.use('Agg')
    import matplotlib.pyplot as plt
    fig, eixos = plt.subplots(2, 1, figsize=(11, 8), height_ratios=(2, 3))
    for ax, so_ligada in zip(eixos, (False, True)):
        ax.axvspan(0, ccr / 1000, color='#2a78d6', alpha=.08, lw=0)
        for ph, cor, nome in ((1, '#2a78d6', 'Saída ligada'), (0, '#767676', 'Saída desligada')):
            ts = sorted(t for t, p in fases if p == ph)
            if not ts or (so_ligada and not ph): continue
            q = np.array([np.percentile(fases[(t, ph)], [5, 50, 95]) for t in ts]); x = np.array(ts) / 1000
            ax.fill_between(x, q[:, 0], q[:, 2], color=cor, alpha=.2, lw=0)
            ax.plot(x, q[:, 1], 'o-', color=cor, ms=4, lw=1.5, label=nome + ' (mediana e faixa de 5 a 95%)')
        if so_ligada:
            ax.axvline(PRIMEIRO / 1000, color='#767676', lw=1, ls=':', label='Início da janela do firmware')
            if sem_cap is not None:
                ax.plot(sem_cap[0] / 1000, sem_cap[1], '--', color='#eb6834', lw=1.5, label='Estimativa sem o capacitor')
        ax.set(xlim=(0, max(ccr / 1000, .5) if so_ligada else 10), ylabel='SW4 (contagens do ADC)',
               title='Só a fase ligada' if so_ligada else 'Período inteiro (fundo azul: saída ligada)')
        ax.set_ylim(bottom=0); ax.grid(alpha=.25); ax.spines[['top', 'right']].set_visible(False); ax.legend(frameon=False)
    eixos[1].set_xlabel('Tempo no período de PWM (ms)')
    fig.tight_layout(); fig.savefig(base + '.png', dpi=110); plt.close(fig)


# ---------------------------------------------------------------- placa

def simbolos(elf):
    nm = subprocess.run([CLT + 'nm.exe', elf], capture_output=True, text=True, check=True).stdout
    return {l.split()[2]: int(l.split()[0], 16) for l in nm.splitlines() if len(l.split()) == 3}


def campos(elf):
    """Deslocamento de vref e temperature no adcData, lido do .elf."""
    r = subprocess.run([CLT + 'gdb.exe', '-batch', '-ex', 'print (int)&((ADC_Data_t*)0)->vref', '-ex',
                        'print (int)&((ADC_Data_t*)0)->temperature', elf], capture_output=True, text=True).stdout
    n = re.findall(r'\$\d+ = (\d+)', r)
    return (int(n[0]), int(n[1])) if len(n) == 2 else (None, None)


def em_uso():
    lista = subprocess.run(['tasklist'], capture_output=True, text=True, errors='replace').stdout.lower()
    return [n for n in ('openocd', 'arm-none-eabi-gdb', 'st-link_gdbserver', 'stm32_programmer', 'cubemonitor') if n in lista]


def medir(args):
    global OFFSETS
    if em_uso():
        sys.exit('ST-Link em uso por %s. Feche o debug e tente de novo.' % ', '.join(em_uso()))
    s = simbolos(args.elf); OFFSETS = campos(args.elf)
    pasta = os.path.join(RAIZ, 'build', 'placa', 'sw4'); os.makedirs(pasta, exist_ok=True)
    base = os.path.join(pasta, time.strftime('sw4_%Y%m%d_%H%M%S'))
    # Trecho do código da placa contra o .elf: endereço errado daria números sem sentido.
    imagem = base + '_elf.bin'
    subprocess.run([CLT + 'objcopy.exe', '-O', 'binary', args.elf, imagem], check=True)
    esperado = open(imagem, 'rb').read(); os.remove(imagem)
    cli = 'C:/ST/STM32CubeCLT_1.22.0/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe'
    lida = base + '_placa.bin'
    r = subprocess.run([cli, '-c', 'port=SWD', 'sn=' + STLINK, 'mode=HOTPLUG', '-r', '0x08010000', hex(len(esperado)), lida],
                       capture_output=True, text=True, errors='replace')
    if not os.path.exists(lida):
        sys.exit('Não consegui ler a placa:\n' + r.stdout[-600:])
    igual = open(lida, 'rb').read()[:len(esperado)] == esperado; os.remove(lida)
    if not igual:
        sys.exit('O firmware da placa não é o deste .elf. Nada foi medido.')
    ide = 'C:/ST/STM32CubeIDE_2.2.0/STM32CubeIDE/plugins/'
    ocd = glob.glob(ide + '*externaltools.openocd*/tools/bin/openocd.exe')[0]
    scripts = glob.glob(ide + '*mcu.debug.openocd*/resources/openocd/st_scripts')[0]
    var = dict(SAIDA='{%s}' % os.path.relpath(base + '.txt', RAIZ).replace('\\', '/'), MS=int(args.segundos * 1000),
               MINIMO=args.minimo, CYCLEN=s['adcSwCycleN'], CYCLEBUF=s['adcSwCycleBuf'], ADCSW=s['adcSw'],
               UWTICK=s['uwTick'], PROT=s['outputProtection'] + 2 * 40, ADCDATA=s['adcData'],
               CFG=s['pdmConfig'] + 32 * 40 + 2 * 96 + 48)
    assert s['adcSwSkip'] == s['adcSwCycleN'] + 16 and s['adcSwFill'] == s['adcSwCycleN'] + 18, 'memória mudou'
    r = subprocess.run([ocd, '-s', scripts, '-c', '; '.join('set %s %s' % kv for kv in var.items()),
                        '-f', 'interface/stlink-dap.cfg', '-c', 'transport select dapdirect_swd',
                        '-c', 'adapter serial ' + STLINK, '-f', 'target/stm32f7x.cfg',
                        '-c', 'gdb_port disabled; tcl_port disabled; telnet_port disabled',
                        '-f', 'Testes/Placa/captura_sw4.tcl'], cwd=RAIZ, capture_output=True, text=True,
                       errors='replace', timeout=args.segundos + 30)
    if not os.path.exists(base + '.txt') or not os.path.getsize(base + '.txt'):
        sys.exit('A captura falhou:\n' + r.stderr[-1200:])
    print('Arquivos:', base + '.txt, .csv e .png')
    analisar(base + '.txt', args.serie, args.rsense)


# ---------------------------------------------------------------- simulação

def simular_arquivo(caminho, nF, duty, i_final=200.0, segundos=6, serie=1000.0, rsense=470.0, atraso=100.0,
                    ruido=3.0, l_r=1500.0, seed=1, gira=True):
    """Gera um arquivo igual ao da placa: circuito, interrupção do ADC2 e leituras do ST-Link fora de fase."""
    rnd = random.Random(seed)
    ccr = 0 if duty == 0 else (duty - 1) * 9999 // 99
    tau_on, tau_off = (serie + rsense) * nF / 1000, serie * nF / 1000    # us
    passo, vpin, corrente = 5, 0.0, 0.0
    ton, toff = instantes(ccr); marcas = {t + 2: ('on', i) for i, t in enumerate(ton)}
    marcas.update({t + 2: ('off', i) for i, t in enumerate(toff)})
    buf = [[[0] * 40, [0] * 40], [[0] * 40, [0] * 40]]; n = [[0, 0], [0, 0]]; skip = [0, 0]
    cheia, ciclos, prox, fase, a = 0, 0, 0.0, 'A', None
    pub = [0, 0, 0, 0]; hist = []; seq = 0
    def cont():
        b = bytearray(20)
        for h in (0, 1): b[h * 8 + 3], b[h * 8 + 7] = n[h]
        b[16], b[17], b[18] = skip[0], skip[1], cheia
        return list(struct.unpack('<5I', b))
    def palavras(x): return list(struct.unpack('<20I', struct.pack('<40H', *x)))
    with open(caminho, 'w') as f:
        for T in range(0, int(segundos * 1e6), passo):
            t = T % PERIODO
            if t == 0 and T:
                am = sorted(buf[cheia][0][:n[cheia][0]]); of = sorted(buf[cheia][1][:n[cheia][1]])
                buf[cheia][0][:len(am)] = am; buf[cheia][1][:len(of)] = of      # a tarefa ordena
                if not skip[cheia]:
                    pub = [int(median(am)) if am else 0, 0, len(am), int(median(of)) if of else 0]
                ciclos += 1; cheia ^= 1; n[cheia] = [0, 0]; seq = (seq + 1) % 33; skip[cheia] = int(seq < 3)
            ligada = t < ccr
            alvo_i = i_final if ligada else 0.0
            corrente += (alvo_i - corrente) * passo / l_r
            if ligada and t >= atraso: alvo, tau = corrente, tau_on
            elif ligada or not gira: alvo, tau = (vpin, tau_on) if ligada else (0.0, tau_on)
            else: alvo, tau = 6200.0, tau_off                                   # nível de falha, 5 V
            vpin += (alvo - vpin) * (1 - 2.718281828 ** (-passo / tau)); vpin = min(vpin, 4400.0)
            m = marcas.get(t - t % passo if t % passo else t) or marcas.get(t + 2)
            if m:
                h = 0 if m[0] == 'on' else 1; valor = vpin + (900 if skip[cheia] else 0) + rnd.gauss(0, ruido)
                buf[cheia][h][n[cheia][h]] = max(0, min(4095, round(valor))); n[cheia][h] += 1
            if T >= prox:                                                       # um acesso do ST-Link
                prox = T + rnd.uniform(450, 750)
                if fase == 'A':
                    a = cont(); q = cheia
                    if sum(n[q]) >= 20: fase = 'ON'
                elif fase == 'ON': on = palavras(buf[q][0]); fase = 'OFF'
                elif fase == 'OFF': off = palavras(buf[q][1]); fase = 'B'
                elif fase == 'B': b = cont(); fase = 'S'
                else:
                    s = bytearray(44); struct.pack_into('<H', s, 6, pub[0]); struct.pack_into('<H', s, 14, pub[0]); s[19] = pub[2]
                    struct.pack_into('<H', s, 26, pub[3]); s[32] = 8 if pub[3] >= 3000 else 0; struct.pack_into('<I', s, 36, ciclos)
                    f.write('P ' + ' '.join(map(str, a + on + off + b + list(struct.unpack('<11I', s)) + [ccr])) + '\n'); fase = 'A'
    return ccr


def caso(c):
    nF, duty, extra = c
    pasta = os.path.join(RAIZ, 'build', 'placa', 'sw4'); os.makedirs(pasta, exist_ok=True)
    nome = os.path.join(pasta, 'sim_%gnF_%d%s.txt' % (nF, duty, ''.join('_%s%g' % kv for kv in extra.items())))
    simular_arquivo(nome, nF, duty, **extra)
    return c, analisar(nome, 1000, 470, mostrar=False)


def simular():
    from multiprocessing import Pool
    casos = [(c, d, {}) for d in (50, 100) for c in (10, 47, 100, 220, 470)]
    casos += [(100, 50, {'l_r': 400}), (100, 50, {'l_r': 5000}), (470, 50, {'l_r': 400}), (10, 50, {'l_r': 400}),
              (100, 50, {'atraso': 250}), (100, 50, {'ruido': 20}), (10, 50, {'ruido': 20}), (470, 50, {'gira': False})]
    with Pool(min(6, os.cpu_count() or 1)) as p: res = p.map(caso, casos)
    print('%-28s %5s %8s %8s %9s %9s %8s %7s' % ('caso', 'duty', 'tau real', 'tau est', 'C est', 'janela', 'final', 'boa em'))
    ruim = 0
    for (c, d, e), r in res:
        if d == 50:      # erro de até 25%, ou um limite que não fica abaixo do valor real
            ruim += not (abs(r['C'] / c - 1) <= .25 if r.get('C') else r.get('C_max', 0) >= c)
        tau = 1.47 * c
        est = '-' if not r.get('tau') else '%.0f' % r['tau']
        cap = '%.0f nF' % r['C'] if r.get('C') else ('< %.0f nF' % r['C_max'] if r.get('C_max') else '-')
        print('%-28s %4d%% %8.0f %8s %9s %9.0f %8.0f %7s' % ('%g nF %s' % (c, e or ''), d, tau, est, cap,
              r['janela'], r['final'], r.get('bom') or '-'))
    print('Casos errados: %d' % ruim)
    sys.exit(ruim > 0)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('acao', choices=['medir', 'analisar', 'simular']); p.add_argument('arquivo', nargs='?')
    p.add_argument('--segundos', type=float, default=20); p.add_argument('--minimo', type=int, default=20)
    p.add_argument('--serie', type=float, default=1000); p.add_argument('--rsense', type=float, default=470)
    p.add_argument('--elf', default=os.path.join(RAIZ, 'build', 'Debug', 'PDM_16_F72_Rtos.elf'))
    a = p.parse_args()
    if a.acao == 'simular': simular()
    elif a.acao == 'analisar':
        OFFSETS = campos(a.elf); analisar(a.arquivo, a.serie, a.rsense)
    else: medir(a)
