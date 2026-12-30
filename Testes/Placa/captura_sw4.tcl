# So le memoria, com o chip rodando. Quem chama e o captura_sw4.py, que define os enderecos.
init
proc w {a n} { return [read_memory $a 32 $n] }
set f [open $::SAIDA w]
set fim [expr {[clock milliseconds] + $::MS}]
set i 0
while {[clock milliseconds] < $fim} {
  # A: contadores (4 palavras), seletor, metade em uso e pendente
  set a [w $::CYCLEN 5]
  set cheia [expr {([lindex $a 4] >> 16) & 1}]
  set n [lindex $a [expr {$cheia * 2}]]
  set m [lindex $a [expr {$cheia * 2 + 1}]]
  set total [expr {(($n >> 24) & 255) + (($m >> 24) & 255)}]
  # Espera ter boa parte do periodo; as leituras ainda gastam uns 2 ms.
  if {$total < $::MINIMO} { continue }
  set base [expr {$::CYCLEBUF + $cheia * 640}]
  set on  [w [expr {$base + 240}] 20]
  set off [w [expr {$base + 560}] 20]
  set b [w $::CYCLEN 5]
  puts $f "P $a $on $off $b [w $::ADCSW 11] [w 0x40001834 1]"
  if {[incr i] % 25 == 1} {
    puts $f "E [w $::UWTICK 1] [w $::PROT 10] [w $::ADCDATA 32] [w 0x40000434 3] [w 0x40020414 1] [w $::CFG 6]"
  }
}
close $f
shutdown
