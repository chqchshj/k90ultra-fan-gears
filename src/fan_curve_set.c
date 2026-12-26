/*
 * fan_curve_set - write PowerKeeper's smart fan curve (misc.fan_state_group)
 *                 in /data/data/com.miui.powerkeeper/databases/user_configure.db
 *
 * The framework's `content call` CLI cannot carry a JSON value (it splits
 * bindings on ':'), and the device has no sqlite3 binary, so the module
 * WebUI uses this small helper instead.
 *
 * usage:
 *   fan_curve_set            print the current value
 *   fan_curve_set <json>     replace the value
 *
 * Links against the device's own /system/lib64/libsqlite.so.
 */
#include <stdio.h>
#include <string.h>

typedef struct sqlite3 sqlite3;

int sqlite3_open(const char *filename, sqlite3 **ppDb);
int sqlite3_close(sqlite3 *db);
int sqlite3_prepare_v2(sqlite3 *db, const char *zSql, int nByte,
		       void **ppStmt, const char **pzTail);
int sqlite3_bind_text(void *stmt, int idx, const char *val, int n,
		      void (*destructor)(void *));
int sqlite3_step(void *stmt);
int sqlite3_busy_timeout(sqlite3 *db, int ms);
int sqlite3_finalize(void *stmt);
const unsigned char *sqlite3_column_text(void *stmt, int col);
const char *sqlite3_errmsg(sqlite3 *db);

#define SQLITE_ROW 100
#define SQLITE_DONE 101
#define SQLITE_TRANSIENT ((void (*)(void *))-1)

#define DB_PATH "/data/data/com.miui.powerkeeper/databases/user_configure.db"
#define KEY     "fan_state_group"

int main(int argc, char **argv)
{
	sqlite3 *db;
	void *stmt;
	int rc;

	if (sqlite3_open(DB_PATH, &db) != 0) {
		fprintf(stderr, "open failed: %s\n", sqlite3_errmsg(db));
		return 1;
	}
	sqlite3_busy_timeout(db, 5000);

	if (argc < 2) {
		rc = sqlite3_prepare_v2(db,
			"SELECT value FROM misc WHERE userId=0 AND name='" KEY "'",
			-1, &stmt, NULL);
		if (rc != 0) {
			fprintf(stderr, "prepare failed: %s\n", sqlite3_errmsg(db));
			sqlite3_close(db);
			return 1;
		}
		if (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *v = (const char *)sqlite3_column_text(stmt, 0);
			printf("%s\n", v ? v : "");
		} else {
			printf("\n");
		}
		sqlite3_finalize(stmt);
		sqlite3_close(db);
		return 0;
	}

	rc = sqlite3_prepare_v2(db,
		"INSERT OR REPLACE INTO misc (userId, name, value) VALUES (0, '" KEY "', ?)",
		-1, &stmt, NULL);
	if (rc != 0) {
		fprintf(stderr, "prepare failed: %s\n", sqlite3_errmsg(db));
		sqlite3_close(db);
		return 1;
	}
	sqlite3_bind_text(stmt, 1, argv[1], (int)strlen(argv[1]), SQLITE_TRANSIENT);
	rc = sqlite3_step(stmt);
	if (rc != SQLITE_DONE) {
		fprintf(stderr, "step failed: %s\n", sqlite3_errmsg(db));
		sqlite3_finalize(stmt);
		sqlite3_close(db);
		return 1;
	}
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	printf("ok\n");
	return 0;
}
