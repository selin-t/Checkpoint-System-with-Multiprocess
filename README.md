# Checkpoint-System-with-Multiprocess

C ile yazılmış, çoklu işlem (multiprocess) yapısında checkpoint (kontrol noktası) mantığını gösteren bir simülasyon. Program 1'den 100'e kadar olan sayıları toplar ve her 10 adımda bir kaldığı yeri dosyaya kaydeder. Çalışan child işlem yarıda kesilirse parent bunu fark edip yeni bir child başlatır ve hesaplama en son kaydedilen noktadan devam eder.

> **Not:** Kodda bir değişiklik olması durumunda `CTRL+SHIFT+B` ile yeniden derlemeyi unutmayın.

## Nasıl Çalışıyor?

- Program açılırken `checkpoint.lock` dosyası üzerinde `flock()` ile kilit alır. Böylece aynı anda iki kopyasının çalışıp yarış durumuna (race condition) girmesi engellenir.
- Yeni çalıştırmada temiz başlamak için varsa eski `checkpoint.txt` ve `checkpoint.tmp` dosyalarını siler.
- Parent işlem `fork()` ile child başlatır ve `waitpid()` ile onu izler.
- Child işlem her adımda 150 ms bekleyerek toplamı ilerletir ve terminale ilerleme çubuğu basar.
- Her 10 adımda bir durum önce `checkpoint.tmp` dosyasına yazılır, `fflush` ve `fsync` ile diske aktarılır, ardından `rename()` ile `checkpoint.txt` üzerine taşınır. Yazma sırasında kesinti olsa bile dosya bozulmaz.
- Child bir sinyalle (`SIGTERM`, `SIGINT` vb.) veya hatayla çıkarsa parent bunu yakalar, 1 saniye bekler ve yeni bir child başlatarak son kayıttan devam eder.
- 100'e ulaşıldığında (`toplam = 5050`) kilit dosyasını temizleyip kapanır.

## Dosyalar

- `checkpoint_sim.c` — Kaynak kod
- `checkpoint_sim` — Derlenmiş çalıştırılabilir dosya
- `checkpoint.txt` — Son kaydedilen durum (`son_n toplam`)
- `.vscode/tasks.json` — VS Code derleme görevi (`CTRL+SHIFT+B`)

## Derleme ve Çalıştırma

POSIX sistem çağrıları (`fork`, `waitpid`, `flock`, `sigaction`) kullanıldığı için Linux veya WSL üzerinde çalıştırılmalıdır.

VS Code kullanıyorsanız `checkpoint_sim.c` açıkken `CTRL+SHIFT+B` ile derleyebilirsiniz. Terminalden derlemek ve çalıştırmak için:

```bash
gcc -g checkpoint_sim.c -o checkpoint_sim
./checkpoint_sim
```

## Kesinti Testi

Program çalışırken başka bir terminalden child PID'sine sinyal gönderip kaldığı yerden devam etmesini deneyebilirsiniz:

```bash
kill -TERM <child_pid>
```

Aynı anda ikinci bir `./checkpoint_sim` çalıştırmayı denediğinizde ise kilit nedeniyle engellendiğini görebilirsiniz.
