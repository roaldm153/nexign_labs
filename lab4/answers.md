### 1. Почему `Mixed` занимает 32 байта?

Поля одинаковые. Ожидал, что `Mixed` займёт 32 байта, а `Packed` уложится в 16.

```text
$ clang++ --version | head -1
Apple clang version 21.0.0 (clang-2100.1.1.101)
$ clang++ -std=c++17 -O2 -Wall -Wextra packing.cpp -o packing
packing.cpp:21:15: warning: taking address of packed member 'b' of class or structure 'Packed' may result in an unaligned pointer value [-Waddress-of-packed-member]
   21 |     int* b = &p.b;
      |               ^~~
1 warning generated.
$ for i in 1 2 3; do ./packing; done
Mixed = 32, Packed = 16
&p = 0x16fb2a030, &p.b = 0x16fb2a031
Mixed = 32, Packed = 16
&p = 0x16bcca030, &p.b = 0x16bcca031
Mixed = 32, Packed = 16
&p = 0x16ef52030, &p.b = 0x16ef52031
```

Сами поля занимают `1 + 4 + 1 + 8 + 2 = 16` байт. В `Mixed` компилятор добавляет 3 байта перед `b`, 7 перед `d` и 6 в конце. Так `int` и `double` получают нужное выравнивание даже в массиве структур. У `Packed` поля идут подряд и занимают ровно 16 байт.

В первом прогоне адрес `&p.b` заканчивается на `031`. Поле `b` лежит сразу за однобайтовым `a`. Здесь `int` требует адрес, кратный четырём. Я вывел адрес. Если разыменовать такой `int*`, получим неопределённое поведение в C++.

### 2. Что быстрее для 10 млн частиц?

Ожидал, что SoA выиграет. За один шаг я обновляю три координаты. Поле `color` цикл пропускает.

```cpp
x[i] += vx[i];
y[i] += vy[i];
z[i] += vz[i];
```

В AoS каждая частица хранит все семь полей вместе. В SoA у каждого поля свой массив. Засекал только проход по частицам. В нечётных прогонах начинал с AoS, в чётных с SoA.

```text
$ clang++ -std=c++17 -O2 -Wall -Wextra particles.cpp -o particles
$ ./particles
sizeof(Particle) = 28
run  AoS ms  SoA ms
  1   10.98    9.90
  2    7.69    5.19
  3    8.69    4.49
  4    8.48    4.46
  5    8.29    4.24
all 10000000 particles match
```

Медиана шага - 8,48 мс у AoS и 4,49 мс у SoA. SoA быстрее в **1,89 раза**. Минимумы - 7,69 и 4,24 мс соответственно.

После пяти шагов я сравнил `x`, `y`, `z` у каждой частицы. В контрольной копии поменял местами `vx` и `vy`. Проверка поймала ошибку на частице 0 и вернула код 1.

```text
particle 0: AoS=(5, 10, 15), SoA=(10, 5, 15)
```

**Сколько данных приносит кэш-линия?**

```text
$ sysctl hw.cachelinesize
hw.cachelinesize: 128
```

В AoS расчёт читает 24 байта из 28. Остальные 4 байта занимает `color`. На линию приходится в среднем `128 × 24 / 28 ≈ 109,7` полезного байта. В SoA в линию каждого из шести массивов помещаются 32 соседних `float`. Цикл использует все 128 байт.

**Что даёт SIMD?**

В SoA четыре соседних `x` лежат подряд. Процессор может сложить их с четырьмя `vx` одной векторной инструкцией. В AoS соседние `x` лежат с шагом 28 байт. Clang посчитал векторизацию цикла AoS невыгодной (строка 35). Для SoA он выбрал ширину 4 (строка 42).

```text
$ clang++ -std=c++17 -O2 -Rpass=loop-vectorize -Rpass-missed=loop-vectorize -c particles.cpp -o /dev/null 2>&1 | grep -E '^particles.cpp:(35|42):.*(vectorization is not beneficial|vectorized loop)' | sort -u
particles.cpp:35:9: remark: the cost-model indicates that vectorization is not beneficial [-Rpass-missed=loop-vectorize]
particles.cpp:42:9: remark: vectorized loop (vectorization width: 4, interleaved count: 1) [-Rpass=loop-vectorize]
```

Отключил автовекторизацию и повторил замер.

```text
$ clang++ -std=c++17 -O2 -fno-vectorize -fno-slp-vectorize particles.cpp -o particles_scalar
$ ./particles_scalar
sizeof(Particle) = 28
run  AoS ms  SoA ms
  1   11.13   10.33
  2   10.76    8.68
  3   11.06    8.68
  4   10.88    8.79
  5   12.00    8.86
all 10000000 particles match
```

Без автовекторизации выигрыш SoA сократился с 1,89 до **1,26 раза** (`11,06 / 8,79` по медианам).

**Когда я бы выбрал AoS?**

Для шага по всем частицам я бы оставил SoA. При столкновении мне может понадобиться одна частица по случайному индексу. Я читаю её координаты и скорость, потом меняю цвет. В AoS все поля `particles[i]` занимают 28 байт подряд. В SoA тот же код обращается к семи массивам.

### 3. Почему соседние счётчики тормозят?

Каждый поток делает 100 млн `fetch_add(1, std::memory_order_relaxed)` со своим счётчиком. Ожидал, что вариант с соседними счётчиками проиграет. Два ядра по очереди запрашивают право записи в одну кэш-линию, хотя меняют разные 8 байт. Это и есть false sharing.

Без аргументов `bench` кладёт счётчики рядом. С аргументом `padded` у каждого счётчика выравнивание 64 байта. Засекал время от создания потоков до завершения обоих `join()`.

**На каких CPU шли потоки?**

`taskset` задаёт пару CPU. Каждый поток через `sched_setaffinity` выбирает один из них. Через `sched_getcpu()` я проверил номер перед циклом и после него. ВМ показывает номера гостевых CPU. Размещение на физических ядрах выбирает гипервизор.

В Docker на ARM64 взял CPU 0 и 1. Linux видит два ядра одного сокета.

```text
$ lscpu -p=CPU,CORE,SOCKET | head -6
# The following is the parsable format, which can be fed to other
# programs. Each different item in every column has an unique ID
# starting usually from zero.
# CPU,Core,Socket
0,0,0
1,1,0
```

```text
$ uname -srmo
Linux 6.12.76-linuxkit aarch64 GNU/Linux
$ getconf LEVEL1_DCACHE_LINESIZE
64
$ g++ -std=c++20 -O2 -g -Wall -Wextra -pthread -no-pie bench.cpp -o bench
$ taskset -c 0,1 ./bench
adjacent 753.73 ms | cpu 0->0 0x413180=100000000 cpu 1->1 0x413188=100000000
$ taskset -c 0,1 ./bench padded
padded 178.41 ms | cpu 0->0 0x4131c0=100000000 cpu 1->1 0x413200=100000000
```

На x86 пересобрал тот же `bench.cpp` в Ubuntu на Intel Xeon (Ice Lake) под KVM. Взял CPU 0 и 32 с разных гостевых сокетов и NUMA-узлов.

```text
$ lscpu -p=CPU,CORE,SOCKET,NODE | awk -F, '!/^#/ && !seen[$3]++'
0,0,0,0
32,16,1,1
$ g++ -std=c++20 -O2 -g -Wall -Wextra -pthread -no-pie bench.cpp -o bench
$ taskset -c 0,32 ./bench
adjacent 3502.59 ms | cpu 0->0 0x4041c0=100000000 cpu 32->32 0x4041c8=100000000
$ taskset -c 0,32 ./bench padded
padded 672.90 ms | cpu 0->0 0x404140=100000000 cpu 32->32 0x404180=100000000
```

**Сколько стоит false sharing?**

На каждой ВМ сделал пять пар прогонов. В нечётных начинал с `./bench`, в чётных с `./bench padded`. Оба счётчика каждый раз дошли до `100000000`.

| Прогон | ARM64 рядом, мс | ARM64 раздельно, мс | x86 рядом, мс | x86 раздельно, мс |
| --- | ---: | ---: | ---: | ---: |
| 1 | 753,73 | 178,41 | 3502,59 | 672,90 |
| 2 | 676,07 | 178,31 | 3790,79 | 669,44 |
| 3 | 707,96 | 179,74 | 3658,75 | 674,05 |
| 4 | 707,12 | 179,59 | 2902,39 | 673,18 |
| 5 | 699,79 | 178,90 | 4183,06 | 675,69 |
| Медиана | 707,12 | 178,90 | 3658,75 | 673,18 |
| Минимум | 676,07 | 178,31 | 2902,39 | 669,44 |

По медианам бенчмарк с раздельными счётчиками быстрее в **3,95 раза** на ARM64 и в **5,44 раза** на x86.

Если добавить потоки, в одну 64-байтовую линию поместятся восемь таких счётчиков. Чем больше ядер одновременно пишут в эту линию, тем чаще она должна переходить между ядрами. Поэтому ожидаю меньше инкрементов в секунду на поток.
