/*
 * 과제 17: 보간 탐색과 색인 검색의 성능 분석 (단일 파일)
 *
 * 빌드: gcc -std=c11 -O2 -Wall -Wextra -o hw17 hw17.c
 * 실행: ./hw17 [-v] [csv_path]
 *       -v          : 과제 출력 형식 뒤에 상세 측정값(성공/실패 구분, 단계별 비교 횟수 등)을 추가 출력
 *       csv_path    : 생략하면 "dataset_id_ascending 1.csv" (없으면 "dataset_id_ascending_1.csv")
 *
 * 모든 탐색은 총점(국어 + 영어 + 수학)을 기준으로, 총점 오름차순으로 정렬된 배열에서 수행한다.
 *
 * [비교 횟수 측정 기준] (모든 탐색 방법에 동일하게 적용)
 *   - 검색 키와 배열(또는 색인표)의 값을 비교하는 연산을 num_cmp() 한 번 호출 = 비교 1회로 센다.
 *     (num_cmp는 <, ==, > 를 한 번에 판별하는 3-way 비교이며 과제 16의 strcmp 규칙과 같다.)
 *   - 보간 탐색의 범위 확인(key와 a[lo], a[hi] 비교)도 검색 키와 배열 값의 비교이므로 센다.
 *   - 총점이 같은 학생을 모두 찾기 위한 추가 비교도 센다.
 *   - 반복문의 인덱스 비교(lo <= hi 등), 정렬, CSV 읽기, 결과 출력은 세지 않는다.
 *
 * 구성:
 *   1. 학생 구조체, CSV 읽기, 총점 기준 정렬
 *   2. 비교 횟수 카운터
 *   3. 이진 탐색 / 보간 탐색 (+ 동일 총점 수집)
 *   4. 색인표 생성과 색인 검색
 *   5. 측정 도구 (정답 확인, 시간 측정)
 *   6. 실험 1, 실험 2, 상세 출력, main
 */

#define _POSIX_C_SOURCE 199309L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ========================================================================
 * 1. 학생 구조체, CSV 읽기, 총점 기준 정렬
 * ====================================================================== */

#define NAME_LEN 64
#define GENDER_LEN 8
#define LINE_LEN 512

typedef struct {
    int  id;                  /* 학번 */
    char name[NAME_LEN];      /* 이름 */
    char gender[GENDER_LEN];  /* 성별 */
    int  korean;              /* 국어 점수 */
    int  english;             /* 영어 점수 */
    int  math;                /* 수학 점수 */
    int  total;               /* 총점 = 국어 + 영어 + 수학 */
} Student;

static void strip_newline(char *s)
{
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r'))
        s[--len] = '\0';
}

/* 한 줄을 Student 하나로 파싱한다. 형식이 맞지 않으면 0, 성공하면 1 */
static int parse_line(char *line, Student *s)
{
    char *fields[6];
    int n = 0;
    char *p = line;

    fields[n++] = p;
    while (*p != '\0' && n < 6) {
        if (*p == ',') {
            *p = '\0';
            fields[n++] = p + 1;
        }
        p++;
    }
    if (n != 6)
        return 0;

    s->id = atoi(fields[0]);
    strncpy(s->name, fields[1], NAME_LEN - 1);
    s->name[NAME_LEN - 1] = '\0';
    strncpy(s->gender, fields[2], GENDER_LEN - 1);
    s->gender[GENDER_LEN - 1] = '\0';
    s->korean  = atoi(fields[3]);
    s->english = atoi(fields[4]);
    s->math    = atoi(fields[5]);
    s->total   = s->korean + s->english + s->math;   /* 총점 계산 */
    return 1;
}

/* CSV를 읽어 학생 배열을 반환 (헤더, CRLF, BOM, 빈 줄 처리). 실패 시 NULL */
static Student *read_students_csv(const char *path, int *count)
{
    FILE *fp = fopen(path, "r");
    if (fp == NULL)
        return NULL;

    int capacity = 1024, n = 0;
    Student *arr = malloc(sizeof(Student) * (size_t)capacity);
    if (arr == NULL) {
        fclose(fp);
        return NULL;
    }

    char line[LINE_LEN];
    int line_no = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        line_no++;
        char *text = line;
        if (line_no == 1 && (unsigned char)text[0] == 0xEF &&
            (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
            text += 3;                              /* UTF-8 BOM 제거 */

        strip_newline(text);
        if (line_no == 1 || text[0] == '\0')        /* 헤더, 빈 줄 */
            continue;

        if (n == capacity) {
            capacity *= 2;
            Student *tmp = realloc(arr, sizeof(Student) * (size_t)capacity);
            if (tmp == NULL) {
                free(arr);
                fclose(fp);
                return NULL;
            }
            arr = tmp;
        }
        if (parse_line(text, &arr[n]))
            n++;
        else
            fprintf(stderr, "Warning: line %d skipped (bad format)\n", line_no);
    }
    fclose(fp);
    *count = n;
    return arr;
}

/* 총점 오름차순, 같으면 학번 오름차순 (정렬은 비교 횟수 측정 대상이 아님) */
static int cmp_student_total(const void *x, const void *y)
{
    const Student *a = (const Student *)x;
    const Student *b = (const Student *)y;
    if (a->total != b->total)
        return (a->total > b->total) - (a->total < b->total);
    return (a->id > b->id) - (a->id < b->id);
}

static int cmp_int(const void *x, const void *y)
{
    int a = *(const int *)x, b = *(const int *)y;
    return (a > b) - (a < b);
}

/* ========================================================================
 * 2. 비교 횟수 카운터와 검색 결과
 * ====================================================================== */

/*
 * Stats: 검색 1회(또는 여러 회)의 비교 횟수 누적값
 *   p1    : 1단계 비교 횟수
 *           (이진/보간 탐색: 일치하는 위치 하나를 찾는 과정, 색인 검색: 색인표 확인)
 *   p2    : 2단계 비교 횟수
 *           (이진/보간 탐색: 같은 총점의 앞뒤 학생을 확인하는 과정, 색인 검색: 구간 내부 순차 탐색)
 *   iters : 반복(루프) 횟수
 */
typedef struct {
    long long p1;
    long long p2;
    long long iters;
} Stats;

/* first: 일치하는 첫 위치(없으면 -1), count: 총점이 같은 학생 수(없으면 0) */
typedef struct {
    int first;
    int count;
} SearchResult;

/* 검색 키와 배열 값의 비교. 호출 1회 = 비교 1회. 반환: key<값이면 -1, 같으면 0, 크면 1 */
static inline int num_cmp(long long *counter, int key, int value)
{
    (*counter)++;
    return (key > value) - (key < value);
}

/* ========================================================================
 * 3. 이진 탐색 / 보간 탐색
 *
 * 두 방법 모두
 *   [1단계] 키와 같은 총점이 있는 위치 하나(pos)를 찾는다.
 *   [2단계] 그 위치에서 좌우로 같은 총점이 이어지는 동안 확인해 동일 총점의 학생을 모두 찾는다.
 * 2단계(collect_equal)는 두 알고리즘이 완전히 같은 함수를 사용한다.
 * ====================================================================== */

static void collect_equal(const int *a, int n, int key, int pos, Stats *st, SearchResult *res)
{
    if (pos < 0) {
        res->first = -1;
        res->count = 0;
        return;
    }
    int l = pos - 1;
    while (l >= 0 && num_cmp(&st->p2, key, a[l]) == 0)
        l--;
    int r = pos + 1;
    while (r < n && num_cmp(&st->p2, key, a[r]) == 0)
        r++;
    res->first = l + 1;
    res->count = r - l - 1;
}

static void binary_search_total(const int *a, int n, int key, Stats *st, SearchResult *res)
{
    int lo = 0, hi = n - 1, pos = -1;
    while (lo <= hi) {
        st->iters++;
        int mid = lo + (hi - lo) / 2;
        int c = num_cmp(&st->p1, key, a[mid]);
        if (c == 0) {
            pos = mid;
            break;
        }
        if (c < 0)
            hi = mid - 1;
        else
            lo = mid + 1;
    }
    collect_equal(a, n, key, pos, st, res);
}

static void interpolation_search_total(const int *a, int n, int key, Stats *st, SearchResult *res)
{
    int lo = 0, hi = n - 1, pos = -1;
    while (lo <= hi) {
        st->iters++;

        /* 범위 확인: 키가 현재 구간의 양 끝 값 밖이면 실패 (끝 값과 같으면 성공) */
        int c = num_cmp(&st->p1, key, a[lo]);
        if (c < 0)
            break;
        if (c == 0) {
            pos = lo;
            break;
        }
        c = num_cmp(&st->p1, key, a[hi]);
        if (c > 0)
            break;
        if (c == 0) {
            pos = hi;
            break;
        }

        /* 여기서는 a[lo] < key < a[hi] 이므로 a[hi] - a[lo] > 0 (0으로 나누지 않음) */
        long long num = (long long)(key - a[lo]) * (hi - lo);
        int mid = lo + (int)(num / (a[hi] - a[lo]));   /* 값의 비율로 위치를 추정 */

        c = num_cmp(&st->p1, key, a[mid]);
        if (c == 0) {
            pos = mid;
            break;
        }
        if (c < 0)
            hi = mid - 1;
        else
            lo = mid + 1;
    }
    collect_equal(a, n, key, pos, st, res);
}

/* ========================================================================
 * 4. 색인표 생성과 색인 검색
 *
 * 정렬된 n개의 데이터를 m개의 연속된 구간으로 나누고, 구간마다 (최대 총점, 시작 위치)를 저장한다.
 * 검색:
 *   [1단계] 색인표를 처음부터 순차적으로 확인해 "구간의 최대 총점 >= key"인 첫 구간을 찾는다.
 *   [2단계] 그 구간의 시작 위치부터 순차 탐색한다. key보다 작은 값은 건너뛰고, 같은 값은 모두 수집하고,
 *           key보다 큰 값을 만나면 멈춘다. (같은 총점이 다음 구간으로 이어질 수 있어 구간 끝에서 멈추지 않는다.)
 * ====================================================================== */

typedef struct {
    int max;     /* 구간의 최대 총점 */
    int start;   /* 구간의 시작 위치 */
} IndexEntry;

/* m개 구간 (1 <= m <= n). 구간 b는 [b*n/m, (b+1)*n/m) */
static void build_index(const int *a, int n, int m, IndexEntry *idx)
{
    for (int b = 0; b < m; b++) {
        int s = (int)((long long)b * n / m);
        int e = (int)((long long)(b + 1) * n / m);
        idx[b].start = s;
        idx[b].max = a[e - 1];
    }
}

/* [1단계] 색인표 확인. key를 포함할 수 있는 구간 번호를 반환 (없으면 m) */
static int index_find_block(const IndexEntry *idx, int m, int key, Stats *st)
{
    for (int b = 0; b < m; b++) {
        st->iters++;
        if (num_cmp(&st->p1, key, idx[b].max) <= 0)
            return b;
    }
    return m;
}

/* [2단계] 구간 내부 순차 탐색 */
static void index_scan_block(const int *a, int n, const IndexEntry *idx, int m, int b,
                             int key, Stats *st, SearchResult *res)
{
    res->first = -1;
    res->count = 0;
    if (b >= m)
        return;
    for (int i = idx[b].start; i < n; i++) {
        int c = num_cmp(&st->p2, key, a[i]);
        if (c > 0)
            continue;               /* a[i] < key */
        if (c == 0) {
            if (res->count == 0)
                res->first = i;
            res->count++;
            continue;               /* 같은 총점 */
        }
        break;                      /* a[i] > key */
    }
}

/* ========================================================================
 * 5. 측정 도구
 * ====================================================================== */

#define MAX_ROUNDS 64
#define MAX_KEYS 256     /* 검색 키 목록의 최대 길이 */

static volatile long long g_sink;   /* 컴파일러가 검색을 지워 버리지 않도록 결과를 누적 */
static int g_mismatch = 0;          /* 정답과 다른 검색 결과 수 (0이어야 함) */

static long long now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

/* 정답: 비교 횟수에 포함되지 않는 일반 lower/upper bound로 첫 위치와 개수를 구한다. */
static void truth_lookup(const int *a, int n, int key, int *first, int *count)
{
    int lo = 0, hi = n;
    while (lo < hi) {
        int mid = lo + (hi - lo) / 2;
        if (a[mid] < key) lo = mid + 1; else hi = mid;
    }
    int up_lo = lo, up_hi = n;
    while (up_lo < up_hi) {
        int mid = up_lo + (up_hi - up_lo) / 2;
        if (a[mid] <= key) up_lo = mid + 1; else up_hi = mid;
    }
    *first = lo;
    *count = up_lo - lo;
}

static void check_result(const int *a, int n, int key, const SearchResult *r)
{
    int f, c;
    truth_lookup(a, n, key, &f, &c);
    if (r->count != c || (c > 0 && r->first != f))
        g_mismatch++;
}

static void summarize(const double *v, int n, double *mean, double *mn, double *sd)
{
    double sum = 0, lo = v[0];
    for (int i = 0; i < n; i++) {
        sum += v[i];
        if (v[i] < lo) lo = v[i];
    }
    double m = sum / n, var = 0;
    for (int i = 0; i < n; i++)
        var += (v[i] - m) * (v[i] - m);
    var /= n;

    /* 표준편차 (math 라이브러리 없이 뉴턴법으로 제곱근 계산) */
    double r = var < 1.0 ? 1.0 : var;
    for (int i = 0; var > 0 && i < 100; i++)
        r = 0.5 * (r + var / r);
    *mean = m;
    *mn = lo;
    *sd = (var > 0) ? r : 0.0;
}

/* 검색 방법 하나의 측정값 */
typedef struct {
    double avg_p1, avg_p2, avg_cmp, avg_iters;      /* 검색 1회당 평균 (키마다 한 번씩 측정해 평균) */
    double time_mean, time_min, time_std;           /* 검색 1회당 시간(ns): 라운드별 평균의 평균/최솟값/표준편차 */
} Measure;

typedef void (*SearchFn)(const int *, int, int, Stats *, SearchResult *);

/*
 * 이진 탐색, 보간 탐색 등 여러 방법을 같은 키 목록으로 측정한다.
 *  - 비교 횟수: 키마다 한 번씩 검색해 누적한 뒤 키 수로 나눈 평균 (반복해도 값이 같으므로 한 번만 측정)
 *  - 실행시간: (키 목록 전체를 repeat번 반복한 시간) / (검색 횟수) 를 한 라운드의 값으로 하고,
 *              rounds번 반복한 라운드 값들의 평균을 사용. 방법들을 라운드마다 번갈아 실행해
 *              시스템 상태 변화가 한 방법에만 유리하게 작용하지 않도록 함. 첫 라운드는 예열이라 제외.
 */
static void measure_methods(const SearchFn *fns, int nf, const int *a, int n,
                            const int *keys, int nk, int rounds, int repeat, Measure *out)
{
    static double per[8][MAX_ROUNDS];
    SearchResult res;
    Stats dummy = {0, 0, 0};

    for (int f = 0; f < nf; f++) {
        Stats st = {0, 0, 0};
        for (int k = 0; k < nk; k++) {
            fns[f](a, n, keys[k], &st, &res);
            check_result(a, n, keys[k], &res);
        }
        out[f].avg_p1 = (double)st.p1 / nk;
        out[f].avg_p2 = (double)st.p2 / nk;
        out[f].avg_cmp = out[f].avg_p1 + out[f].avg_p2;
        out[f].avg_iters = (double)st.iters / nk;
    }

    for (int r = -1; r < rounds; r++) {
        for (int f = 0; f < nf; f++) {
            long long t0 = now_ns();
            for (int rep = 0; rep < repeat; rep++)
                for (int k = 0; k < nk; k++) {
                    fns[f](a, n, keys[k], &dummy, &res);
                    g_sink += res.count;
                }
            long long t1 = now_ns();
            if (r >= 0)
                per[f][r] = (double)(t1 - t0) / ((double)repeat * nk);
        }
    }
    for (int f = 0; f < nf; f++)
        summarize(per[f], rounds, &out[f].time_mean, &out[f].time_min, &out[f].time_std);
}

/* 색인 검색(m 하나)의 측정값 */
typedef struct {
    int m;
    double avg_idx_cmp, avg_inner_cmp, avg_cmp;     /* 색인표 확인 / 구간 내부 / 합계 (검색 1회 평균) */
    double time_total, time_index, time_inner;      /* 검색 1회 시간(ns): 전체 / 색인표 확인만 / 구간 내부 탐색만 (각각 따로 측정) */
    double time_std;                                /* 전체 시간의 라운드별 표준편차 */
    double build_ns;                                /* 색인표 1회 생성 시간(ns) — 검색 비용과 별도로 측정 */
} IndexMeasure;

#define BUILD_REPEAT 200

static void measure_index(const int *a, int n, int m, const int *keys, int nk,
                          int rounds, int repeat, IndexEntry *idx, IndexMeasure *out)
{
    static double tt[MAX_ROUNDS], ti[MAX_ROUNDS], tn[MAX_ROUNDS];
    static int blk[MAX_KEYS];           /* 키마다 색인표에서 찾은 구간 번호 (구간 내부 탐색 시간 측정용) */
    SearchResult res;
    Stats dummy = {0, 0, 0};

    out->m = m;

    /* 색인표 생성 비용 (검색 비용과 구분) */
    long long t0 = now_ns();
    for (int i = 0; i < BUILD_REPEAT; i++) {
        build_index(a, n, m, idx);
        g_sink += idx[m - 1].max;
    }
    out->build_ns = (double)(now_ns() - t0) / BUILD_REPEAT;

    /* 비교 횟수 + 정답 확인 */
    Stats st = {0, 0, 0};
    for (int k = 0; k < nk; k++) {
        int b = index_find_block(idx, m, keys[k], &st);
        blk[k] = b;
        index_scan_block(a, n, idx, m, b, keys[k], &st, &res);
        check_result(a, n, keys[k], &res);
    }
    out->avg_idx_cmp = (double)st.p1 / nk;
    out->avg_inner_cmp = (double)st.p2 / nk;
    out->avg_cmp = out->avg_idx_cmp + out->avg_inner_cmp;

    /* 실행시간: 전체 검색 / 색인표 확인만 / 구간 내부 탐색만 하는 루프를 라운드마다 번갈아 측정 */
    for (int r = -1; r < rounds; r++) {
        long long s0 = now_ns();
        for (int rep = 0; rep < repeat; rep++)
            for (int k = 0; k < nk; k++) {
                int b = index_find_block(idx, m, keys[k], &dummy);
                index_scan_block(a, n, idx, m, b, keys[k], &dummy, &res);
                g_sink += res.count;
            }
        long long s1 = now_ns();
        for (int rep = 0; rep < repeat; rep++)
            for (int k = 0; k < nk; k++)
                g_sink += index_find_block(idx, m, keys[k], &dummy);
        long long s2 = now_ns();
        for (int rep = 0; rep < repeat; rep++)
            for (int k = 0; k < nk; k++) {
                index_scan_block(a, n, idx, m, blk[k], keys[k], &dummy, &res);
                g_sink += res.count;
            }
        long long s3 = now_ns();
        if (r >= 0) {
            tt[r] = (double)(s1 - s0) / ((double)repeat * nk);
            ti[r] = (double)(s2 - s1) / ((double)repeat * nk);
            tn[r] = (double)(s3 - s2) / ((double)repeat * nk);
        }
    }
    double mn, sd;
    summarize(tt, rounds, &out->time_total, &mn, &sd);
    out->time_std = sd;
    summarize(ti, rounds, &out->time_index, &mn, &sd);
    summarize(tn, rounds, &out->time_inner, &mn, &sd);
}

/* ========================================================================
 * 검색 키 선택
 *   성공 키   : 학생 100명을 무작위로 골라 그 학생의 총점을 키로 사용 (총점 분포를 따라 선택됨)
 *   실패 키(범위 안) : 최솟값과 최댓값 사이에 있지만 어떤 학생도 갖지 않는 총점
 *   실패 키(범위 밖) : 최솟값보다 작은 5개, 최댓값보다 큰 5개
 *   검색 키 목록은 [성공][실패-범위 안][실패-범위 밖] 순서로 저장한다.
 * ====================================================================== */

#define NUM_SUCCESS 100
#define MAX_FAIL_IN 8
#define NUM_FAIL_OUT_EACH 5
#define SEED 20240601u

typedef struct {
    int keys[MAX_KEYS];
    int n_succ, n_fail_in, n_fail_out, total;
} KeySet;

static unsigned int xorshift32(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void build_keyset(const int *a, int n, KeySet *ks, unsigned int seed)
{
    unsigned int state = seed;
    int cnt = 0;

    ks->n_succ = NUM_SUCCESS;
    for (int i = 0; i < NUM_SUCCESS; i++)
        ks->keys[cnt++] = a[xorshift32(&state) % (unsigned int)n];

    ks->n_fail_in = 0;
    for (int t = a[0] + 1; t < a[n - 1] && ks->n_fail_in < MAX_FAIL_IN; t++) {
        int f, c;
        truth_lookup(a, n, t, &f, &c);
        if (c == 0) {
            ks->keys[cnt++] = t;
            ks->n_fail_in++;
        }
    }

    ks->n_fail_out = 0;
    for (int i = 1; i <= NUM_FAIL_OUT_EACH; i++) {
        ks->keys[cnt++] = a[0] - i;
        ks->keys[cnt++] = a[n - 1] + i;
        ks->n_fail_out += 2;
    }
    ks->total = cnt;
}

/* ========================================================================
 * 6. 실험, 출력, main
 * ====================================================================== */

#define EXP1_ROUNDS 50
#define EXP1_REPEAT 1000
#define EXP2_ROUNDS 25
#define EXP2_REPEAT 20

/* 실험 2에서 과제 출력 표에 넣는 m 값 (작은 값부터 증가). 마지막에 m = n도 추가한다. */
static const int BASE_M[] = {1, 2, 5, 10, 20, 50, 100, 150, 200, 250, 300, 400, 500,
                             1000, 2000, 5000, 10000};

typedef struct {
    IndexMeasure im;
    int is_base;     /* 과제 출력 표에 넣는 m인지 */
} Exp2Row;

static int cmp_exp2_row(const void *x, const void *y)
{
    return ((const Exp2Row *)x)->im.m - ((const Exp2Row *)y)->im.m;
}

static void print_exp1_header(void)
{
    printf("Method               Avg.Comparisons    Avg.Time\n");
    printf("------------------------------------------------\n");
}

static void print_exp1_row(const char *name, const Measure *ms)
{
    printf("%-21s%-19.2f%.1f ns\n", name, ms->avg_cmp, ms->time_mean);
}

/* 정렬된 총점 배열의 분포 요약 (-v) */
static void print_distribution(const int *a, int n)
{
    int distinct = 0, max_run = 0, max_run_val = 0, run = 0;
    int q1 = a[n / 4], q2 = a[n / 2], q3 = a[(3 * n) / 4];
    for (int i = 0; i < n; i++) {
        if (i == 0 || a[i] != a[i - 1]) {
            distinct++;
            run = 1;
        } else {
            run++;
        }
        if (run > max_run) {
            max_run = run;
            max_run_val = a[i];
        }
    }
    printf("[Data]\n");
    printf("students            : %d\n", n);
    printf("total score range   : %d ~ %d\n", a[0], a[n - 1]);
    printf("distinct totals     : %d (average %.1f students per total, max %d at total %d)\n",
           distinct, (double)n / distinct, max_run, max_run_val);
    printf("quartiles (25/50/75): %d / %d / %d\n\n", q1, q2, q3);
}

static void run_reference(int n)
{
    /* 비교용: 총점처럼 몰려 있지 않고 0 ~ 9,999,999에 고르게 퍼진 n개의 값 */
    int *ref = malloc(sizeof(int) * (size_t)n);
    if (ref == NULL)
        return;
    unsigned int state = SEED + 7u;
    for (int i = 0; i < n; i++)
        ref[i] = (int)(xorshift32(&state) % 10000000u);
    qsort(ref, (size_t)n, sizeof(int), cmp_int);

    KeySet ks;
    ks.n_succ = NUM_SUCCESS;
    int cnt = 0;
    for (int i = 0; i < NUM_SUCCESS; i++)
        ks.keys[cnt++] = ref[xorshift32(&state) % (unsigned int)n];
    int fails = 0;
    while (fails < 14) {
        int key = (int)(xorshift32(&state) % 10000000u);
        int f, c;
        truth_lookup(ref, n, key, &f, &c);
        if (c == 0) {
            ks.keys[cnt++] = key;
            fails++;
        }
    }
    ks.total = cnt;

    const SearchFn fns[2] = {binary_search_total, interpolation_search_total};
    Measure ms[2];
    measure_methods(fns, 2, ref, n, ks.keys, ks.total, EXP1_ROUNDS, EXP1_REPEAT, ms);

    printf("[Reference] uniformly spread values (no duplicates, %d values in 0 ~ 9,999,999)\n", n);
    printf("Method               Avg.Comparisons    Avg.Loops    Avg.Time\n");
    printf("-------------------------------------------------------------\n");
    printf("%-21s%-19.2f%-13.2f%.1f ns\n", "Binary Search", ms[0].avg_cmp, ms[0].avg_iters, ms[0].time_mean);
    printf("%-21s%-19.2f%-13.2f%.1f ns\n", "Interpolation Search", ms[1].avg_cmp, ms[1].avg_iters, ms[1].time_mean);
    printf("\n");
    free(ref);
}

int main(int argc, char *argv[])
{
    int verbose = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-v") == 0)
            verbose = 1;
        else
            path = argv[i];
    }

    /* ---- 1. 데이터 준비: CSV 읽기, 총점 계산, 총점 오름차순 정렬 ---- */
    int n = 0;
    Student *students = NULL;
    if (path != NULL) {
        students = read_students_csv(path, &n);
    } else {
        students = read_students_csv("dataset_id_ascending 1.csv", &n);
        if (students == NULL)
            students = read_students_csv("dataset_id_ascending_1.csv", &n);
    }
    if (students == NULL || n == 0) {
        fprintf(stderr, "Error: cannot read CSV.\nUsage: %s [-v] [csv_path]\n", argv[0]);
        free(students);
        return 1;
    }
    qsort(students, (size_t)n, sizeof(Student), cmp_student_total);

    /* 탐색 대상: 정렬된 학생들의 총점 배열 (a[i]는 정렬된 i번째 학생의 총점) */
    int *a = malloc(sizeof(int) * (size_t)n);
    IndexEntry *idx = malloc(sizeof(IndexEntry) * (size_t)n);
    if (a == NULL || idx == NULL) {
        fprintf(stderr, "Error: out of memory\n");
        return 1;
    }
    for (int i = 0; i < n; i++)
        a[i] = students[i].total;

    KeySet ks;
    build_keyset(a, n, &ks, SEED);

    /* ---- 2. 실험 1: 이진 탐색 vs 보간 탐색 ---- */
    const SearchFn fns[2] = {binary_search_total, interpolation_search_total};
    Measure e1[2];
    measure_methods(fns, 2, a, n, ks.keys, ks.total, EXP1_ROUNDS, EXP1_REPEAT, e1);

    printf("[Experiment 1]\n");
    print_exp1_header();
    print_exp1_row("Binary Search", &e1[0]);
    print_exp1_row("Interpolation Search", &e1[1]);
    printf("\n");

    /* ---- 3. 실험 2: 색인표 크기 m에 따른 색인 검색 ---- */
    Exp2Row rows[128];
    int nrows = 0;
    int nbase = (int)(sizeof(BASE_M) / sizeof(BASE_M[0]));
    for (int i = 0; i < nbase; i++) {
        if (BASE_M[i] <= n) {
            rows[nrows].im.m = BASE_M[i];
            rows[nrows].is_base = 1;
            nrows++;
        }
    }
    rows[nrows].im.m = n;               /* 구간 하나가 데이터 하나인 경우 */
    rows[nrows].is_base = 1;
    nrows++;

    if (verbose) {                      /* 최적의 m 근처를 더 촘촘히 확인하기 위한 추가 m (표 출력에는 넣지 않음) */
        for (int m = 60; m <= 400; m += 20) {
            int exists = 0;
            for (int i = 0; i < nrows; i++)
                if (rows[i].im.m == m) exists = 1;
            if (!exists && m <= n) {
                rows[nrows].im.m = m;
                rows[nrows].is_base = 0;
                nrows++;
            }
        }
        qsort(rows, (size_t)nrows, sizeof(Exp2Row), cmp_exp2_row);
    }

    for (int i = 0; i < nrows; i++)
        measure_index(a, n, rows[i].im.m, ks.keys, ks.total, EXP2_ROUNDS, EXP2_REPEAT, idx, &rows[i].im);

    printf("[Experiment 2]\n");
    printf("Index Size (m)    Avg.Comparisons    Avg.Time\n");
    printf("------------------------------------------------\n");
    int best_base = -1;
    for (int i = 0; i < nrows; i++) {
        if (!rows[i].is_base)
            continue;
        printf("%-18d%-19.2f%.1f ns\n", rows[i].im.m, rows[i].im.avg_cmp, rows[i].im.time_total);
        if (best_base < 0 || rows[i].im.avg_cmp < rows[best_base].im.avg_cmp)
            best_base = i;
    }
    printf("\nBest Index Size : %d\n", rows[best_base].im.m);

    /* ---- 4. 상세 출력 (-v) ---- */
    if (verbose) {
        printf("\n");
        print_distribution(a, n);
        printf("[Keys] %d keys: %d success, %d fail (inside range, absent), %d fail (outside range)\n",
               ks.total, ks.n_succ, ks.n_fail_in, ks.n_fail_out);
        printf("[Repeat] Experiment 1: %d rounds x %d repetitions of the whole key list per method\n",
               EXP1_ROUNDS, EXP1_REPEAT);
        printf("         Experiment 2: %d rounds x %d repetitions per m, index build averaged over %d builds\n\n",
               EXP2_ROUNDS, EXP2_REPEAT, BUILD_REPEAT);

        /* 실험 1 상세: 키 종류별 */
        struct { const char *label; int from; int len; } cats[4] = {
            {"all keys",                 0,                          ks.total},
            {"success keys",             0,                          ks.n_succ},
            {"fail keys (inside range)", ks.n_succ,                  ks.n_fail_in},
            {"fail keys (outside range)", ks.n_succ + ks.n_fail_in,  ks.n_fail_out}
        };
        printf("[Detail 1] p1 = locating one match, p2 = checking neighbours with the same total\n");
        printf("%-27s %-13s %8s %8s %9s %7s %10s %9s\n",
               "Keys", "Method", "p1", "p2", "Total", "Loops", "Time(ns)", "StdDev");
        printf("---------------------------------------------------------------------------------------------\n");
        for (int c = 0; c < 4; c++) {
            Measure ms[2];
            measure_methods(fns, 2, a, n, ks.keys + cats[c].from, cats[c].len,
                            EXP1_ROUNDS, EXP1_REPEAT, ms);
            const char *names[2] = {"Binary", "Interpolation"};
            for (int f = 0; f < 2; f++)
                printf("%-27s %-13s %8.2f %8.2f %9.2f %7.2f %10.1f %9.1f\n",
                       f == 0 ? cats[c].label : "", names[f], ms[f].avg_p1, ms[f].avg_p2,
                       ms[f].avg_cmp, ms[f].avg_iters, ms[f].time_mean, ms[f].time_std);
        }
        printf("\n");

        run_reference(n);

        /* 실험 2 상세 */
        printf("[Detail 2] index search (all keys)\n");
        printf("%-7s %9s %9s %9s %11s %11s %11s %10s %12s\n",
               "m", "IdxCmp", "InnerCmp", "TotalCmp", "Time(ns)", "IdxTime", "InnerTime", "StdDev", "Build(ns)");
        printf("-------------------------------------------------------------------------------------------------------\n");
        int best_all = 0, best_time = 0;
        for (int i = 0; i < nrows; i++) {
            const IndexMeasure *im = &rows[i].im;
            printf("%-7d %9.2f %9.2f %9.2f %11.1f %11.1f %11.1f %10.1f %12.1f%s\n",
                   im->m, im->avg_idx_cmp, im->avg_inner_cmp, im->avg_cmp,
                   im->time_total, im->time_index, im->time_inner, im->time_std, im->build_ns,
                   rows[i].is_base ? "" : "  (extra)");
            if (im->avg_cmp < rows[best_all].im.avg_cmp) best_all = i;
            if (im->time_total < rows[best_time].im.time_total) best_time = i;
        }
        printf("\nBest m by comparisons (all tested m): %d (%.2f)\n",
               rows[best_all].im.m, rows[best_all].im.avg_cmp);
        printf("Best m by time        (all tested m): %d (%.1f ns)\n",
               rows[best_time].im.m, rows[best_time].im.time_total);
    }

    if (g_mismatch != 0)
        fprintf(stderr, "Warning: %d searches returned a wrong result\n", g_mismatch);

    free(idx);
    free(a);
    free(students);
    return g_mismatch == 0 ? 0 : 2;
}
