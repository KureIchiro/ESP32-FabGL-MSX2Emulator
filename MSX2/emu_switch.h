// ============================================================================
//  機種の切り替え(全機種で同じファイル。起動用プログラム EmuLauncher と組で使う)
//  ・SD の /EMU に機種ごとのプログラム(<ID>.BIN)と、次に起動する機種の ID を書いた NEXT.TXT を置く
//  ・各機種は起動時(SD を開いたあと)に emuSwitchCheck を呼ぶ。NEXT.TXT の機種が自分でなく、その .BIN があれば、
//    起動用プログラム(factory パーティション)に切り替えて再起動する。起動用プログラムが .BIN を書き込んで起動する
//  ・起動メニューの「Next」で次に起動する機種を選ぶ。左右で選び、Enter で決める(このときだけ NEXT.TXT に書く)。
//    電源を入れ直すかリセットすると切り替わる
//  ・パーティションの分け方は partitions.csv(全機種と起動用プログラムで同じ。スケッチのフォルダに置く)
//  ・SD は POSIX の stat / open / read / write で読み書きする(Arduino の File と String はヒープを取るので使わない)。
//    SD.begin のマウント先は既定の "/sd"
// ============================================================================
#pragma once
#include <Arduino.h>
#include <SD.h>
#include <fcntl.h>
#include <unistd.h>
#include <strings.h>
#include <sys/stat.h>
#include <esp_partition.h>
#include <esp_ota_ops.h>

#define EMU_SD_MOUNT  "/sd"
#define EMU_DIR       "/EMU"
#define EMU_NEXT_FILE "/EMU/NEXT.TXT"
#define EMU_COUNT     10
static const char *const EMU_ID[EMU_COUNT]   = { "MSX", "MSX2", "MARKIII", "PC88", "X1", "X1TURBO", "MZ2500", "MD", "PCE", "SNES" };
static const char *const EMU_NAME[EMU_COUNT] = { "MSX", "MSX2+", "MARK III", "PC-8801mkIISR", "X1", "X1turbo", "MZ-2500", "MEGA DRIVE", "PC ENGINE", "SUPER FAMICOM" };

static inline int emuIndexOf(const char *id) {
  for (int i = 0; i < EMU_COUNT; i++) if (strcasecmp(id, EMU_ID[i]) == 0) return i;
  return -1;
}
static inline const char *emuBinPath(int i, char *buf, size_t n) {
  snprintf(buf, n, EMU_DIR "/%s.BIN", EMU_ID[i]);
  return buf;
}
static inline bool emuBinExists(int i) {
  if (i < 0 || i >= EMU_COUNT) return false;
  char p[40];
  snprintf(p, sizeof(p), EMU_SD_MOUNT EMU_DIR "/%s.BIN", EMU_ID[i]);
  struct stat st;
  return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static inline const esp_partition_t *emuLauncherPartition() {
  const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, nullptr);
  uint8_t magic = 0;
  if (!p || esp_partition_read(p, 0, &magic, 1) != ESP_OK || magic != 0xE9) return nullptr;
  return p;
}

static inline int emuReadNext() {
  const int fd = open(EMU_SD_MOUNT EMU_NEXT_FILE, O_RDONLY);
  if (fd < 0) return -1;
  char s[16];
  const int n = read(fd, s, sizeof(s) - 1);
  close(fd);
  if (n <= 0) return -1;
  s[n] = 0;
  char *b = s;
  while (*b == ' ' || *b == '\t') b++;
  char *e = b;
  while (*e && *e != '\r' && *e != '\n' && *e != ' ' && *e != '\t') e++;
  *e = 0;
  return emuIndexOf(b);
}
static inline bool emuWriteNext(int i) {
  if (i < 0 || i >= EMU_COUNT) return false;
  struct stat st;
  if (stat(EMU_SD_MOUNT EMU_DIR, &st) != 0) mkdir(EMU_SD_MOUNT EMU_DIR, 0777);
  const int fd = open(EMU_SD_MOUNT EMU_NEXT_FILE, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) return false;
  char s[16];
  const int n = snprintf(s, sizeof(s), "%s\r\n", EMU_ID[i]);
  const bool ok = write(fd, s, n) == n && fsync(fd) == 0;
  return close(fd) == 0 && ok;
}

static inline void emuSwitchCheck(const char *myId) {
  const int next = emuReadNext();
  if (next < 0 || strcasecmp(myId, EMU_ID[next]) == 0) return;
  if (!emuBinExists(next)) { Serial.printf("EMU: " EMU_DIR "/%s.BIN not found, staying on %s\n", EMU_ID[next], myId); return; }
  const esp_partition_t *p = emuLauncherPartition();
  if (!p) { Serial.println("EMU: launcher not installed (see EmuLauncher)"); return; }
  Serial.printf("EMU: switching to %s\n", EMU_ID[next]);
  if (esp_ota_set_boot_partition(p) == ESP_OK) { SD.end(); delay(50); esp_restart(); }
}

static int emuNextSaved = -1;

static inline int emuNextInit(const char *myId) {
  const int next = emuReadNext(), me = emuIndexOf(myId);
  emuNextSaved = (next >= 0 && (next == me || emuBinExists(next))) ? next : me;
  return emuNextSaved;
}
static inline int emuNextStep(int cur, int dir, const char *myId) {
  if (!emuLauncherPartition()) return cur;
  const int me = emuIndexOf(myId), d = dir < 0 ? EMU_COUNT - 1 : 1;
  if (cur < 0) cur = me;
  for (int k = 1; k <= EMU_COUNT; k++) {
    const int i = (cur + k * d) % EMU_COUNT;
    if (i == me || emuBinExists(i)) return i;
  }
  return cur;
}
static inline bool emuNextCommit(int cur) {
  if (cur < 0 || !emuLauncherPartition()) return false;
  if (!emuWriteNext(cur)) { Serial.println("EMU: cannot write " EMU_NEXT_FILE); return false; }
  emuNextSaved = cur;
  return true;
}
static const char *const EMU_SHORT[EMU_COUNT] = { "MSX", "MSX2+", "MARK III", "PC-88", "X1", "X1turbo", "MZ-2500", "MD", "PCE", "SFC" };
static inline void emuNextLabel(int cur, const char *myId, char *buf, size_t n) {
  const int me = emuIndexOf(myId);
  if (cur < 0) cur = me < 0 ? 0 : me;
  const char *suffix = !emuLauncherPartition() ? " (NO LAUNCHER)"
                     : cur != emuNextSaved ? " (AFTER RESET)"
                     : cur != me ? " (NEXT AFTER RESET)" : "";
  if (snprintf(buf, n, "%s%s", EMU_NAME[cur], suffix) >= (int)n) snprintf(buf, n, "%s%s", EMU_SHORT[cur], suffix);
}
