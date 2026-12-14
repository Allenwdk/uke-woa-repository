// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include "../src/uke_qtee_proto.h"

static int g_Pass = 0;
static int g_Fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { \
        g_Pass++; \
    } else { \
        printf("FAIL: %s (line %d)\n", msg, __LINE__); \
        g_Fail++; \
    } \
} while (0)

static void TestMinkMarshalUnmarshal(void)
{
    uke_u8 wire[512];
    uke_u8 inData[5] = { 0x11U, 0x22U, 0x33U, 0x44U, 0x55U };
    uke_u8 outData[8] = { 0 };
    UKE_MINK_ARG args[3];
    uke_u32 counts = UKE_MINK_COUNTS(1, 1, 0, 1);
    uke_u32 len;

    memset(args, 0, sizeof(args));
    args[0].Ptr  = inData;
    args[0].Size = sizeof(inData);
    args[1].Ptr  = outData;
    args[1].Size = sizeof(outData);
    args[2].IsObj = 1U;

    len = UkeMinkMarshalRequest(0x1234U, 2U, counts, args, wire, sizeof(wire));
    CHECK(len >= 48U && (len & 7U) == 0U, "Mink marshal returns 8-byte aligned size");
    CHECK(wire[0] == 0x34U && wire[1] == 0x12U, "handle little-endian");
    CHECK(wire[4] == 2U, "op encoded");
    CHECK((wire[8] | ((uke_u32)wire[9] << 8U)) == 0x1011U, "counts 0x1011 encoded");

    /* Simulate TZ in-place update of BO[0] and OO[0] in WireIn */
    {
        uke_u32 boOff = (uke_u32)wire[20] | ((uke_u32)wire[21] << 8U);
        wire[boOff + 0U] = 0xAAU;
        wire[boOff + 1U] = 0xBBU;
        wire[boOff + 2U] = 0xCCU;
        wire[boOff + 3U] = 0xDDU;
        wire[24] = 4U; wire[25] = 0U; /* actual out size = 4 */
        /* Populate OO[0] handle = 7 at wire[28..31] */
        wire[28] = 7U; wire[29] = 0U; wire[30] = 0U; wire[31] = 0U;
    }

    CHECK(UkeMinkUnmarshalResponse(wire, len, counts, args) == 1, "unmarshal succeeds");
    CHECK(args[1].Size == 4U && outData[0] == 0xAAU && outData[3] == 0xDDU, "BO payload copied");
    CHECK(args[2].Handle == 7, "OO handle extracted");
}

static void TestMinkBoBounds(void)
{
    /* Two BOs followed by an OO. The second BO has padding after its payload,
     * so capacity+1 fits on the wire but cannot fit at the destination. */
    const uke_u32 counts = UKE_MINK_COUNTS(0, 2, 0, 1);
    UKE_MINK_ARG args[3] = { 0 };
    uke_u8 wire[64] = { 0 };
    uke_u8 first[2] = { 9, 9 }, second[4] = { 9, 9, 9, 9 };
    const uke_u8 untouched[4] = { 9, 9, 9, 9 };
    uke_u32 len, firstOff, secondOff;

    args[0].Ptr = first;
    args[0].Size = sizeof(first);
    args[1].Ptr = second;
    args[1].Size = 3U;
    args[2].Handle = -1;
    len = UkeMinkMarshalRequest(1U, 0U, counts, args, wire, sizeof(wire));
    CHECK(len == 56U, "marshaled two BOs and OO");
    if (len != 56U) return;
    firstOff = wire[12];
    secondOff = wire[20];
    wire[firstOff] = 1U;
    memcpy(wire + secondOff, "xyz", 3U);
    wire[16] = 1U;
    wire[24] = 4U;
    wire[28] = 7U;
    CHECK(!UkeMinkUnmarshalResponse(wire, len, counts, args), "reject in-wire BO above caller capacity");
    CHECK(!memcmp(first, untouched, sizeof(first)) && !memcmp(second, untouched, sizeof(second)),
          "bad second BO leaves both destinations untouched");
    CHECK(args[0].Size == 2U && args[1].Size == 3U && args[2].Handle == -1 && !args[2].IsObj,
          "failure does not publish lengths or an output handle");

    wire[24] = 3U;
    CHECK(!UkeMinkUnmarshalResponse(wire, secondOff + 2U, counts, args), "BO payload truncated by one");
    CHECK(!UkeMinkUnmarshalResponse(wire, 35U, counts, args), "descriptor table truncated by one");
    wire[20] = 12U;
    CHECK(!UkeMinkUnmarshalResponse(wire, len, counts, args), "nonempty BO points into header");
    memset(wire + 20U, 0xff, 4U);
    CHECK(!UkeMinkUnmarshalResponse(wire, len, counts, args), "BO offset would wrap on addition");
    wire[20] = (uke_u8)secondOff;
    memset(wire + 21U, 0, 3U);

    args[0].Ptr = NULL; /* Same discard convention as sendRequest's request echo. */
    wire[16] = 3U;
    CHECK(!UkeMinkUnmarshalResponse(wire, len, counts, args), "discarded BO still enforces capacity");
    args[0].Size = 0U;
    wire[16] = 1U;
    CHECK(!UkeMinkUnmarshalResponse(wire, len, counts, args), "zero capacity rejects a nonempty BO");
    wire[16] = 0U;
    wire[12] = (uke_u8)(secondOff + 3U);
    CHECK(UkeMinkUnmarshalResponse(wire, secondOff + 3U, counts, args), "zero BO at end and exact-fit BO valid");
    CHECK(args[0].Size == 0U && args[1].Size == 3U && !memcmp(second, "xyz", 3U) && second[3] == 9U &&
          args[2].Handle == 7, "actual lengths, payload and handle published together");
    args[0].Size = 2U;
    wire[12] = (uke_u8)firstOff;
    wire[16] = 1U;
    CHECK(UkeMinkUnmarshalResponse(wire, len, counts, args) && args[0].Size == 1U,
          "valid nonempty discarded echo accepted");
}

static void TestBufferedCommandAlias(void)
{
    union { UKE_QTEE_TA_CMD_REQ Req; UKE_QTEE_TA_CMD_RSP Rsp; } systemBuffer;
    const UKE_QTEE_TA_CMD_RSP empty = { 0 };
    char name[UKE_QTEE_TA_NAME_MAX];
    uke_u8 copy[3];
    memset(&systemBuffer, 0xa5, sizeof(systemBuffer));
    memcpy(systemBuffer.Req.AppName, "test", 5U);
    systemBuffer.Req.ReqLen = sizeof(copy);
    systemBuffer.Req.RspCap = 5U;
    memcpy(systemBuffer.Req.ReqData, "abc", sizeof(copy));
    UkeQteePrepareBufferedCommand(&systemBuffer.Req, &systemBuffer.Rsp, name, copy, systemBuffer.Req.ReqLen);
    CHECK(!strcmp(name, "test") && !memcmp(copy, "abc", sizeof(copy)), "aliased IOCTL preserves request");
    CHECK(!memcmp(&systemBuffer.Rsp, &empty, sizeof(empty)), "aliased output initialized after snapshot");
}

static void TestDevAuthLengths(void)
{
    uke_u8 rsp[24] = { 0 }, data[16] = { 0 }, empty[16] = { 0 };
    uke_u32 outLen = 99U;
    uke_i32 status = -1;
    rsp[4] = sizeof(data);
    memset(rsp + 8U, 0x67, sizeof(data));
    CHECK(!UkeDevAuthParseRsp(rsp, 7U, &status, data, sizeof(data), &outLen) && outLen == 0U,
          "short header invalidates prior length");
    CHECK(!UkeDevAuthParseRsp(rsp, 23U, &status, data, sizeof(data), &outLen) && !outLen,
          "23 bytes cannot contain the declared 16-byte payload");
    CHECK(!UkeDevAuthParseRsp(rsp, 24U, &status, data, 15U, &outLen) && !outLen && !memcmp(data, empty, 16U),
          "small output capacity never returns a partial payload");
    CHECK(!UkeDevAuthParseRsp(rsp, 24U, &status, NULL, 16U, &outLen) && !outLen, "missing destination rejected");
    CHECK(UkeDevAuthParseRsp(rsp, 24U, &status, data, sizeof(data), &outLen) && status == 0 &&
          outLen == 16U && !memcmp(data, rsp + 8U, 16U), "24 bytes and exact capacity accepted");
    rsp[0] = 5U;
    rsp[4] = 0U;
    CHECK(UkeDevAuthParseRsp(rsp, 8U, &status, NULL, 0U, &outLen) && status == 5 && !outLen,
          "empty framed error preserves TA status");
}

static void TestCborAndDevAuth(void)
{
    uke_u8 cbor[32];
    uke_u32 cborLen = UkeMinkBuildClientCredsCbor(1700000000000ULL, cbor, sizeof(cbor));
    uke_u8 uid[16] = { 0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef,0x10,0x20,0x30,0x40,0x50,0x60,0x70,0x80 };
    uke_u8 km[4]   = { 0xde,0xad,0xbe,0xef };
    uke_u8 chal[16]= { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
    uke_u8 payload[64];
    uke_u8 req[UKE_DEVAUTH_BUF_BYTES];
    uke_u8 rsp[UKE_DEVAUTH_BUF_BYTES];
    uke_u8 outTok[32];
    uke_i32 taSt = -1;
    uke_u32 outLen = 0U;

    CHECK(cborLen == 13U && cbor[0] == 0xA2U && cbor[1] == 0x01U && cbor[3] == 0x06U && cbor[4] == 0x1BU,
          "CBOR creds map layout valid");

    CHECK(UkeDevAuthPackTokenGetPayload(uid, km, chal, payload, sizeof(payload)) == 56U,
          "token_get payload length == 56");
    CHECK(memcmp(payload, "0123456789abcdef1020304050607080", 32U) == 0, "UID lowercase hex encoded");
    CHECK(memcmp(payload + 32U, "deadbeef", 8U) == 0, "KeyMeta lowercase hex encoded");
    CHECK(memcmp(payload + 40U, chal, 16U) == 0, "Raw 16B challenge appended");

    CHECK(UkeDevAuthBuildCmd(UKE_DEVAUTH_CMD_TOKEN_GET_OFFLINE, payload, 56U, req, sizeof(req)) == UKE_DEVAUTH_BUF_BYTES,
          "DevAuth cmd built");
    CHECK(req[0] == 1U && req[4] == 0x20U && req[5] == 0x20U && req[8] == 56U, "DevAuth header fields match");

    memset(rsp, 0, sizeof(rsp));
    rsp[4] = 16U;
    memcpy(rsp + 8U, chal, 16U);
    CHECK(UkeDevAuthParseRsp(rsp, sizeof(rsp), &taSt, outTok, sizeof(outTok), &outLen) == 1,
          "DevAuth rsp parsed");
    CHECK(taSt == 0 && outLen == 16U && memcmp(outTok, chal, 16U) == 0, "DevAuth token bytes match");
    CHECK(UkeDevAuthCrc32((const uke_u8 *)"123456789", 9U) == 0xCBF43926U, "IEEE CRC32 standard vector");
}

static void TestRpmbAndMemFsListeners(void)
{
    uke_u8 rbuf[64];
    static UKE_QTEE_MEMFS fs;
    static uke_u8 fbuf[0x5000];
    uke_u32 cmdOut = 0U;
    uke_i32 fd;
    const char *path = "/mnt/vendor/persist/data/devauth/uid_list";
    const char *msg  = "DEVAUTH-UID-TEST";

    /* RPMB INIT v2 response formatting */
    memset(rbuf, 0xCC, sizeof(rbuf));
    CHECK(UkeQteeRpmbFormatInitRsp(rbuf, sizeof(rbuf), 2U, 0, 32768U, 32U, 9U) == 1, "RPMB init v2 formatted");
    CHECK(*(uke_u32 *)(rbuf + 0x00U) == UKE_RPMB_LISTENER_CMD_INIT &&
          *(uke_u32 *)(rbuf + 0x04U) == 2U &&
          *(uke_u32 *)(rbuf + 0x08U) == 0U &&
          *(uke_u32 *)(rbuf + 0x0CU) == 32768U &&
          *(uke_u32 *)(rbuf + 0x10U) == 32U &&
          *(uke_u32 *)(rbuf + 0x14U) == 9U,
          "RPMB init v2 fields match librpmb.so ABI");

    /* RPMB RW response header */
    CHECK(UkeQteeRpmbFormatRwRsp(rbuf, sizeof(rbuf), 0, 1024U) == 1, "RPMB rw rsp formatted");
    CHECK(*(uke_u32 *)(rbuf + 0x04U) == 0U &&
          *(uke_u32 *)(rbuf + 0x08U) == 1024U &&
          *(uke_u32 *)(rbuf + 0x0CU) == UKE_RPMB_LISTENER_RSP_OFFSET,
          "RPMB rw rsp offsets match librpmb.so ABI");

    /* MemFS open(missing, RDONLY) -> -1 + ENOENT */
    memset(&fs, 0, sizeof(fs));
    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_OPEN;
    memcpy(fbuf + 4U, path, strlen(path) + 1U);
    *(uke_u32 *)(fbuf + 0x104U) = 0U; /* O_RDONLY */
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 && cmdOut == UKE_FS_LISTENER_CMD_OPEN,
          "MemFS open missing dispatched");
    CHECK((uke_i32)(*(uke_u32 *)(fbuf + 4U)) == -1 && fs.LastErrno == 2, "MemFS open missing returns ENOENT");

    /* MemFS open(O_CREAT|O_WRONLY) -> write -> fstat -> close -> reopen -> read */
    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_OPEN;
    memcpy(fbuf + 4U, path, strlen(path) + 1U);
    *(uke_u32 *)(fbuf + 0x104U) = 0x41U; /* O_CREAT|O_WRONLY */
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0, "MemFS create ok");
    fd = (uke_i32)(*(uke_u32 *)(fbuf + 4U));
    CHECK(fd >= 100, "MemFS create returned valid fd");

    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_WRITE;
    *(uke_u32 *)(fbuf + 4U) = (uke_u32)fd;
    memcpy(fbuf + 8U, msg, 16U);
    *(uke_u32 *)(fbuf + UKE_FS_LISTENER_WRITE_LEN_OFF) = 16U;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 && *(uke_u32 *)(fbuf + 4U) == 16U,
          "MemFS write stored 16 bytes");

    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_FSTAT;
    *(uke_u32 *)(fbuf + 4U) = (uke_u32)fd;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 &&
          *(uke_u32 *)(fbuf + 0x64U) == 0U &&
          *(uke_u64 *)(fbuf + 0x30U) == 16ULL,
          "MemFS fstat reports exact 16-byte size");

    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_CLOSE;
    *(uke_u32 *)(fbuf + 4U) = (uke_u32)fd;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 && *(uke_u32 *)(fbuf + 4U) == 0U,
          "MemFS close ok");

    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_OPEN;
    memcpy(fbuf + 4U, path, strlen(path) + 1U);
    *(uke_u32 *)(fbuf + 0x104U) = 0U;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0, "MemFS reopen ok");
    fd = (uke_i32)(*(uke_u32 *)(fbuf + 4U));
    CHECK(fd >= 100, "MemFS reopen valid fd");

    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)(fbuf + 0U) = UKE_FS_LISTENER_CMD_READ;
    *(uke_u32 *)(fbuf + 4U) = (uke_u32)fd;
    *(uke_u32 *)(fbuf + 8U) = 64U;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 &&
          *(uke_u32 *)(fbuf + UKE_FS_LISTENER_READ_RET_OFF) == 16U &&
          memcmp(fbuf + 4U, msg, 16U) == 0,
          "MemFS read matches written payload");

    fs.LastErrno = 9;
    UkeQteeMemFsCloseSession(&fs);
    CHECK(fs.LastErrno == 0 && !fs.Fds[fd - 100].InUse && fs.Fds[fd - 100].Pos == 0U,
          "D0 exit retires open descriptors and listener errors");
    UkeQteeMemFsCloseSession(&fs);
    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)fbuf = UKE_FS_LISTENER_CMD_OPEN;
    memcpy(fbuf + 4U, path, strlen(path) + 1U);
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 &&
          *(uke_u32 *)(fbuf + 4U) == 100U, "D0 entry reopens first descriptor");
    memset(fbuf, 0, sizeof(fbuf));
    *(uke_u32 *)fbuf = UKE_FS_LISTENER_CMD_READ;
    *(uke_u32 *)(fbuf + 4U) = 100U;
    *(uke_u32 *)(fbuf + 8U) = 64U;
    CHECK(UkeQteeMemFsDispatch(&fs, fbuf, sizeof(fbuf), &cmdOut) == 0 &&
          *(uke_u32 *)(fbuf + UKE_FS_LISTENER_READ_RET_OFF) == 16U &&
          memcmp(fbuf + 4U, msg, 16U) == 0, "D0 exit preserves RAM file contents");
}

int main(void)
{
    TestMinkMarshalUnmarshal();
    TestMinkBoBounds();
    TestBufferedCommandAlias();
    TestDevAuthLengths();
    TestCborAndDevAuth();
    TestRpmbAndMemFsListeners();
    printf("UKE_QTEE_HOST_TEST: pass=%d fail=%d\n", g_Pass, g_Fail);
    return (g_Fail == 0) ? 0 : 1;
}
