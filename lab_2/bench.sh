
F=data_5000000.txt
TS="1 2 4 6 8 16 128 1024"    

run(){ ./avg128 -t $1 -m 65536 $F | grep -oP 'Время \(мс\): \K[0-9.]+'; }
best(){ for i in 1 2 3; do run $1; done | sort -n | head -1; }

Tseq=$(best 0)
echo "Последовательная: $Tseq мс"
echo "Потоков | Время (мс) | Ускорение | Эффективность"
for t in $TS; do
  T=$(best $t)
  echo "$t $T" | awk -v s=$Tseq '{printf "%d | %.1f | %.2f | %.3f\n",$1,$2,s/$2,s/$2/$1}'
done