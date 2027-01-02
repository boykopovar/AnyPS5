import contextlib
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import guest_pointer_audit
import progress


def findings(source):
    return [(entry["function"], entry["parameter"], entry["kinds"]) for entry in guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))]


class AccessTests(unittest.TestCase):
    def test_each_direct_access_kind_is_reported(self):
        source = (
            "int APS5_VABI sceExampleMember(Info* info) { info->size = 4; return 0; }\n"
            "int APS5_VABI sceExampleIndex(std::uint32_t* values) { values[1] = 0; return 0; }\n"
            "int APS5_VABI sceExampleDereference(std::uint64_t* out) { *out = 7; return 0; }\n"
            "int APS5_VABI sceExampleCopy(void* out) { const int v = 1; std::memcpy(out, &v, sizeof(v)); return 0; }\n"
            "int APS5_VABI sceExampleLength(const char* path) { return static_cast<int>(std::strlen(path)); }\n"
            "int APS5_VABI sceExampleRead(const Attr* const* attr) { if (!*attr) return 1; return 0; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleMember", "info", ["member"]),
            ("sceExampleIndex", "values", ["index"]),
            ("sceExampleDereference", "out", ["dereference"]),
            ("sceExampleCopy", "out", ["library call"]),
            ("sceExampleLength", "path", ["library call"]),
            ("sceExampleRead", "attr", ["dereference"]),
        ])

    def test_a_dereference_after_a_closing_parenthesis_is_reported(self):
        source = (
            "int APS5_VABI sceExampleGuarded(int* out) { if (out) *out = 7; return 0; }\n"
            "long long APS5_VABI sceExampleConverted(const int* value) { return (long long)*value; }\n"
            "void APS5_VABI sceExampleFilled(char* text, int count) { while (count--) *text++ = 0; }\n"
            "void APS5_VABI sceExampleObject(void* self, bool ready) { if (ready) *static_cast<int*>(self) = 0; }\n"
            "int APS5_VABI sceExampleNested(const Info* const* table) { Info value;\n"
            "  return GuestCopyIn_nid_no_patch(&value, (const void*)*table, sizeof(value)) ? 0 : 14; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleGuarded", "out", ["dereference"]),
            ("sceExampleConverted", "value", ["dereference"]),
            ("sceExampleFilled", "text", ["dereference"]),
            ("sceExampleObject", "self", ["dereference"]),
            ("sceExampleNested", "table", ["dereference"]),
        ])

    def test_a_dereference_after_else_or_a_relational_or_arithmetic_operator_is_reported(self):
        source = (
            "int APS5_VABI sceExampleElse(int* out, bool ready) { if (ready) return 0; else *out = 1; return 0; }\n"
            "bool APS5_VABI sceExampleLess(const int* p, int n) { return n < *p; }\n"
            "int APS5_VABI sceExampleElement(const int* p, const int* t) { return t[*p]; }\n"
            "long APS5_VABI sceExampleScaled(const int* p, long n) { return static_cast<long>(n) * *p; }\n"
            "bool APS5_VABI sceExampleDeclared(void* p) { int** q = nullptr; return (int*)p == *q; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleElse", "out", ["dereference"]),
            ("sceExampleLess", "p", ["dereference"]),
            ("sceExampleElement", "p", ["dereference"]),
            ("sceExampleElement", "t", ["index"]),
            ("sceExampleScaled", "p", ["dereference"]),
        ])

    def test_an_asterisk_before_a_member_or_element_is_not_a_dereference_of_the_parameter(self):
        source = (
            "long APS5_VABI sceExampleProduct(const Info* info, long count) { return (count) * info->size; }\n"
            "long APS5_VABI sceExampleScaled(const long* values, long count) { return (count) * values[0]; }\n"
            "void APS5_VABI sceExampleAssigned(Holder* self) { if (self->state) *self->state = 1; }\n"
            "int APS5_VABI sceExampleLoaded(const Holder* self) { return *self->state; }\n"
            "int APS5_VABI sceExampleCast(const void* self) { return *static_cast<const Holder*>(self)->state; }\n"
            "long APS5_VABI sceExampleElement(const void* table, long count) { return (count) * static_cast<const long*>(table)[0]; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleProduct", "info", ["member"]),
            ("sceExampleScaled", "values", ["index"]),
            ("sceExampleAssigned", "self", ["member"]),
            ("sceExampleLoaded", "self", ["member"]),
            ("sceExampleCast", "self", ["member"]),
            ("sceExampleElement", "table", ["index"]),
        ])

    def test_parameter_patterns_read_an_asterisk_after_a_closing_parenthesis(self):
        dereference = dict(guest_pointer_audit.parameter_patterns("out")[1])["dereference"]
        self.assertIsNotNone(dereference.search("if (out) *out = 7;"))
        self.assertIsNone(dereference.search("return (count) * out->size;"))
        self.assertIsNone(dereference.search("return (count) * out[0];"))

    def test_array_parameters_are_pointer_parameters(self):
        source = (
            "int APS5_VABI sceExampleValues(const int values[]) { return values[0]; }\n"
            "int APS5_VABI sceExampleTable(const Info* const table[], int count) { return table[0]->size + count; }\n"
            "int APS5_VABI sceExampleSized(struct waitfd fds[4]) { fds[0].fd = 1; return 0; }\n"
            "int APS5_VABI sceExampleCopied(int values[]) { int first = 0;\n"
            "  if (!GuestCopyIn_nid_no_patch(&first, values, sizeof(first))) return 14; return first; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleValues", "values", ["index"]),
            ("sceExampleTable", "table", ["index"]),
            ("sceExampleSized", "fds", ["index"]),
        ])

    def test_accesses_through_a_cast_are_reported(self):
        source = (
            "void APS5_VABI sceExampleInit(void* self) { *static_cast<std::uint8_t*>(self) = 0; }\n"
            "int APS5_VABI sceExampleMember(void* info) { return reinterpret_cast<Info*>( info )->size; }\n"
            "int APS5_VABI sceExampleIndex(const void* values) { return static_cast<const int*>(values)[1]; }\n"
            "int APS5_VABI sceExampleConst(const Info* info) { const_cast<Info*>(info)->size = 0; return 0; }\n"
            "int APS5_VABI sceExampleNested(void* table) { return (*static_cast<std::map<int, std::vector<int>>*>(table))[0][0]; }\n"
            "int APS5_VABI sceExampleSize(void* out) { return static_cast<int>(sizeof(*static_cast<Info*>(out))); }\n"
            "int APS5_VABI sceExamplePassed(void* out) { return Fill(static_cast<Info*>(out)); }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleInit", "self", ["dereference"]),
            ("sceExampleMember", "info", ["member"]),
            ("sceExampleIndex", "values", ["index"]),
            ("sceExampleConst", "info", ["member"]),
            ("sceExampleNested", "table", ["dereference"]),
        ])

    def test_accesses_through_a_cast_and_offset_are_reported(self):
        source = (
            "int APS5_VABI sceExampleOffset(const void* mode) { unsigned long long v;\n"
            "  memcpy(&v, static_cast<const unsigned char*>(mode) + 0x10, sizeof(v)); return static_cast<int>(v); }\n"
            "int APS5_VABI sceExampleParen(const void* mode) { unsigned int v;\n"
            "  memcpy(&v, (mode) + 4, sizeof(v)); return static_cast<int>(v); }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleOffset", "mode", ["library call"]),
            ("sceExampleParen", "mode", ["library call"]),
        ])

    def test_an_offset_on_another_pointer_is_not_reported(self):
        source = (
            "int APS5_VABI sceExampleOther(const void* mode) { unsigned long long v;\n"
            "  memcpy(&v, other + 0x10, sizeof(v)); return static_cast<int>(v); }\n"
        )
        self.assertEqual(findings(source), [])

    def test_safe_helpers_and_non_pointer_parameters_are_not_reported(self):
        source = (
            "int APS5_VABI sceExampleOut(std::uint64_t* out) { const std::uint64_t v = 7;\n"
            "  if (!GuestCopyOut_nid_no_patch(out, &v, sizeof(v))) return 14; return 0; }\n"
            "int APS5_VABI sceExampleIn(const Info* info) { Info copy{};\n"
            "  if (!GuestCopyIn_nid_no_patch(&copy, info, sizeof(copy))) return 14; return copy.size; }\n"
            "int APS5_VABI sceExamplePath(const char* path) { std::string s; return CopyGuestPath_nid_no_patch(path, s); }\n"
            "int APS5_VABI sceExampleMember(Info* info) { const int v = 1; return WriteGuest(&info->size, v); }\n"
            "int APS5_VABI sceExampleMembers(Info* info) { int values[2]{}; return WriteGuestBytes(info->values, values, sizeof(values)); }\n"
            "int APS5_VABI sceExampleRead(const Info* info) { Info copy{}; return ReadGuest(info, copy); }\n"
            "int APS5_VABI sceExampleReadBytes(const Info* info) { Info copy{}; return ReadGuestBytes(&copy, info, sizeof(copy)); }\n"
            "int APS5_VABI sceExampleElement(int** table) { const int v = 1; return WriteGuest(&table[0], v); }\n"
            "int APS5_VABI sceExampleCallback(void (*callback)(int), int value) { callback(value); return value * 2; }\n"
            "int APS5_VABI sceExampleReference(Info& info) { info.size = 1; return 0; }\n"
            "int APS5_VABI sceExampleNull(void* out) { return out == nullptr ? 22 : 0; }\n"
        )
        self.assertEqual(findings(source), [])

    def test_addressed_members_in_conditional_branches_are_not_reported(self):
        source = (
            "int APS5_VABI sceExampleBranches(Info* out, bool flag) { const int v = 1;\n"
            "  return GuestCopyOut_nid_no_patch(flag ? &out->a : &out->b, &v, sizeof(v)); }\n"
        )
        self.assertEqual(findings(source), [])

    def test_an_address_only_callee_does_not_report_its_addressed_argument(self):
        source = (
            "int APS5_VABI sceExampleLookup(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleValue(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch(info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleMixed(Info* info) { return info->size + (FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 1 : 0); }\n"
            "int APS5_VABI sceExampleOther(Info* info) { return SomeChecker(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleMemberCall(Info* info) { return info->checker(&info->bitmap); }\n"
            "int APS5_VABI sceExampleSpace(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch (&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleNewline(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch\n (&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleComment(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch/*gap*/(&info->bitmap) ? 0 : 1; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleValue", "info", ["member"]),
            ("sceExampleMixed", "info", ["member"]),
            ("sceExampleOther", "info", ["member"]),
            ("sceExampleMemberCall", "info", ["member"]),
        ])

    def test_a_shadowed_address_only_name_keeps_the_exemption_off(self):
        source = (
            "int APS5_VABI sceExampleLambda(Info* info) { auto FreeTypeIsRegisteredBitmap_nid_no_patch = [](void*) { return 1; };\n"
            "  return FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap); }\n"
            "int APS5_VABI sceExampleParameter(Info* info, bool (*FreeTypeIsRegisteredBitmap_nid_no_patch)(const void*)) {\n"
            "  return FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleLambda", "info", ["member"]),
            ("sceExampleParameter", "info", ["member"]),
        ])

    def test_an_address_only_name_from_a_macro_keeps_the_exemption_off(self):
        text = guest_pointer_audit.source_code(
            "#define FreeTypeIsRegisteredBitmap_nid_no_patch(p) (*(p))\n"
            "int APS5_VABI sceExampleMacro(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
        )
        helpers = guest_pointer_audit.Helpers([], macros=("FreeTypeIsRegisteredBitmap_nid_no_patch",))
        entries = [(entry["function"], entry["parameter"], entry["kinds"])
                   for entry in guest_pointer_audit.audit_text(text, helpers, "Export.cpp")]
        self.assertEqual(entries, [("sceExampleMacro", "info", ["member"])])

    def test_a_dereference_used_to_compute_a_safe_wrapper_argument_is_reported(self):
        source = (
            "int APS5_VABI sceExampleWrite(int** table) { const int v = 1; return WriteGuest(*table, v); }\n"
            "int APS5_VABI sceExampleRead(int** table) { int v = 0; return ReadGuest(v, *table); }\n"
            "int APS5_VABI sceExampleWriteElement(int** table) { const int v = 1; return WriteGuest(table[0], v); }\n"
            "int APS5_VABI sceExampleReadElement(int** table) { int v = 0; return ReadGuest(v, table[0]); }\n"
            "int APS5_VABI sceExampleNestedElement(int** table) { const int v = 1; return WriteGuest(&table[table[0][0]], v); }\n"
            "int APS5_VABI sceExampleMemberValue(Info* info) { int local = 0; return WriteGuest(&local, info->size + 1); }\n"
            "int APS5_VABI sceExampleDirectMemberValue(Info* info) { int local = 0; return WriteGuest(&local, info->size); }\n"
            "int APS5_VABI sceExampleStringLength(const char* path) { std::size_t local = 0; return WriteGuest(&local, std::strlen(path)); }\n"
            "int APS5_VABI sceExampleConditionalMember(Info* info) { const int v = 1; return GuestCopyOut_nid_no_patch(info->flag ? &info->a : &info->b, &v, sizeof(v)); }\n"
            "int APS5_VABI sceExampleConditionalIndex(int** table, bool flag) { const int v = 1; return GuestCopyOut_nid_no_patch(flag ? &table[table[0][0]] : &table[1], &v, sizeof(v)); }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleWrite", "table", ["dereference"]),
            ("sceExampleRead", "table", ["dereference"]),
            ("sceExampleWriteElement", "table", ["index"]),
            ("sceExampleReadElement", "table", ["index"]),
            ("sceExampleNestedElement", "table", ["index"]),
            ("sceExampleMemberValue", "info", ["member"]),
            ("sceExampleDirectMemberValue", "info", ["member"]),
            ("sceExampleStringLength", "path", ["library call"]),
            ("sceExampleConditionalMember", "info", ["member"]),
            ("sceExampleConditionalIndex", "table", ["index"]),
        ])

    def test_qualified_members_named_like_the_parameter_are_not_reported(self):
        source = (
            "int APS5_VABI sceExampleMember(std::uint32_t* devices, Service& service) { return service.devices[0]; }\n"
            "int APS5_VABI sceExampleNested(std::uint32_t* slots, const Log& log) { return log.slots[1]; }\n"
            "int APS5_VABI sceExampleBoth(std::uint32_t* devices, Service& service) { devices[1] = service.devices[0]; return 0; }\n"
        )
        self.assertEqual(findings(source), [("sceExampleBoth", "devices", ["index"])])

    def test_evaluated_guest_copy_pointer_argument_is_reported(self):
        source = (
            "int APS5_VABI sceExampleNested(int** guest) { int out = 0; "
            "GuestCopyIn_nid_no_patch(&out, *guest, sizeof(out)); return out; }\n"
            "int APS5_VABI sceExampleWrapped(int** guest) { int out = 0; "
            "GuestCopyIn_nid_no_patch(&out, Wrap(*guest), sizeof(out)); return out; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleNested", "guest", ["dereference"]),
            ("sceExampleWrapped", "guest", ["dereference"]),
        ])

    def test_unevaluated_guest_copy_pointer_argument_is_not_reported(self):
        source = (
            "int APS5_VABI sceExampleSize(int** guest) { int out = 0; "
            "GuestCopyIn_nid_no_patch(&out, sizeof(*guest) ? guest : guest, sizeof(out)); return out; }\n"
            "int APS5_VABI sceExampleCallSize(int** guest) { int out = 0; "
            "return sizeof(GuestCopyIn_nid_no_patch(&out, *guest, sizeof(out))); }\n"
        )
        self.assertEqual(findings(source), [])

    def test_a_safe_copy_does_not_hide_other_direct_accesses(self):
        source = (
            "int APS5_VABI sceExampleMixed(Info* p) { Info local{};\n"
            "  GuestCopyIn_nid_no_patch(&local, p, sizeof(local)); p[1] = local; return 0; }\n"
            "int APS5_VABI sceExampleSizeof(int* p, int* q) { int v = 0;\n"
            "  GuestCopyOut_nid_no_patch(q, &v, sizeof(*p)); *p = 1; return 0; }\n"
        )
        self.assertEqual(findings(source), [("sceExampleMixed", "p", ["index"]), ("sceExampleSizeof", "p", ["dereference"])])

    def test_safe_call_arguments_and_unevaluated_operands_are_not_accesses(self):
        source = (
            "int APS5_VABI sceExampleField(Info* out) { const int v = 1;\n"
            "  return GuestCopyOut_nid_no_patch(&out->size, &v, sizeof(out->size)) ? 0 : 14; }\n"
            "int APS5_VABI sceExampleArray(Info* out) { const char v[4]{};\n"
            "  return GuestCopyOut_nid_no_patch(out->name, v, sizeof(v)) ? 0 : 14; }\n"
            "int APS5_VABI sceExampleSize(Info* info) { return static_cast<int>(sizeof(*info) + alignof(decltype(info[0]))); }\n"
        )
        self.assertEqual(findings(source), [])

    def test_evaluated_safe_call_arguments_are_accesses(self):
        source = (
            "int APS5_VABI sceExampleSize(Info* p) { Info local{}; return GuestCopyIn_nid_no_patch(&local, p, p->size); }\n"
            "int APS5_VABI sceExampleLength(const char* p) { char v[8]{}; return GuestCopyIn_nid_no_patch(v, p, std::strlen(p)); }\n"
        )
        self.assertEqual(findings(source), [("sceExampleSize", "p", ["member"]), ("sceExampleLength", "p", ["library call"])])

    def test_comparisons_in_call_arguments_do_not_hide_operands(self):
        source = "int APS5_VABI sceExampleClamp(int* p, int n, int limit) { int source[2]{}; std::copy_n(source, n < limit ? n : limit, p); return 0; }\n"
        self.assertEqual(findings(source), [("sceExampleClamp", "p", ["library call"])])

    def test_every_pointer_operand_of_a_copy_or_fill_is_checked(self):
        source = (
            "int APS5_VABI sceExampleCopyTo(const int* first, int* p) { std::copy(first, first + 2, p); return 0; }\n"
            "int APS5_VABI sceExampleCopyN(int* p) { int v[2]{}; std::copy_n(v, 2, reinterpret_cast<int*>(p)); return 0; }\n"
            "int APS5_VABI sceExampleNested(char* p, int n) { std::memset(Offset(n), 0, Size(p, n)); return 0; }\n"
            "int APS5_VABI sceExampleFillValue(int** p) { int* values[2]{}; std::fill(values, values + 2, p[0]); return 0; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleCopyTo", "first", ["library call"]),
            ("sceExampleCopyTo", "p", ["library call"]),
            ("sceExampleCopyN", "p", ["library call"]),
            ("sceExampleFillValue", "p", ["index"]),
        ])

    def test_format_strings_are_pointer_operands(self):
        source = (
            "int APS5_VABI sceExampleSn(const char* p) { char values[32]{}; return std::snprintf(values, sizeof(values), p, 1); }\n"
            "int APS5_VABI sceExampleS(const char* p) { char values[32]{}; return sprintf(values, p, 1); }\n"
            "int APS5_VABI sceExampleValue(const char* p) { char values[32]{}; return std::snprintf(values, sizeof(values), \"%p\", p); }\n"
        )
        self.assertEqual(findings(source), [("sceExampleSn", "p", ["library call"]), ("sceExampleS", "p", ["library call"])])

    def test_string_search_concatenation_and_conversion_operands_are_checked(self):
        source = (
            "int APS5_VABI sceExampleFind(const void* p, std::size_t n) { return std::memchr(p, 0, n) != nullptr; }\n"
            "int APS5_VABI sceExampleAppend(char* out, const char* in) { std::strcat(out, in); return 0; }\n"
            "int APS5_VABI sceExampleAppendN(char* out, const char* in) { std::strncat(out, in, 4); return 0; }\n"
            "int APS5_VABI sceExampleFirst(const char* p) { return std::strchr(p, '=') != nullptr; }\n"
            "int APS5_VABI sceExampleLast(const char* p) { return std::strrchr(p, '_') != nullptr; }\n"
            "int APS5_VABI sceExampleSearch(const char* p, const char* q) { return std::strstr(p, q) != nullptr; }\n"
            "int APS5_VABI sceExampleAny(const char* p, const char* q) { return std::strpbrk(p, q) != nullptr; }\n"
            "int APS5_VABI sceExampleSpan(const char* p, const char* q) { return static_cast<int>(std::strspn(p, q)); }\n"
            "int APS5_VABI sceExampleBreak(const char* p, const char* q) { return static_cast<int>(std::strcspn(p, q)); }\n"
            "long long APS5_VABI sceExampleParse(const char* p, char** end) { return std::strtoll(p, end, 10); }\n"
            "long long APS5_VABI sceExampleParseLocal(const char* p) { char* end = nullptr; return std::strtoll(p, &end, 10); }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleFind", "p", ["library call"]),
            ("sceExampleAppend", "out", ["library call"]),
            ("sceExampleAppend", "in", ["library call"]),
            ("sceExampleAppendN", "out", ["library call"]),
            ("sceExampleAppendN", "in", ["library call"]),
            ("sceExampleFirst", "p", ["library call"]),
            ("sceExampleLast", "p", ["library call"]),
            ("sceExampleSearch", "p", ["library call"]),
            ("sceExampleSearch", "q", ["library call"]),
            ("sceExampleAny", "p", ["library call"]),
            ("sceExampleAny", "q", ["library call"]),
            ("sceExampleSpan", "p", ["library call"]),
            ("sceExampleSpan", "q", ["library call"]),
            ("sceExampleBreak", "p", ["library call"]),
            ("sceExampleBreak", "q", ["library call"]),
            ("sceExampleParse", "p", ["library call"]),
            ("sceExampleParse", "end", ["library call"]),
            ("sceExampleParseLocal", "p", ["library call"]),
        ])

    def test_line_is_the_earliest_access_of_any_kind(self):
        entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code("int APS5_VABI sceExampleEarly(Info* p)\n{\n  p[0] = {};\n  p->field = 1;\n  return 0;\n}\n"))
        self.assertEqual((entry["line"], entry["kinds"]), (3, ["index", "member"]))

    def test_comments_and_literals_are_ignored(self):
        source = "int APS5_VABI sceExampleText(Info* info) { // info->size = 4;\n  return Log(\"info->size *info info[0]\"); }\n"
        self.assertEqual(findings(source), [])

    def test_line_counts_blank_spliced_and_commented_lines(self):
        source = ("int APS5_VABI sceExampleBlank(int* out)\n{\n\n\n  /* one\n     two */\n  const char* s = R\"(a\nb)\";\n"
                  "  int wide = 1 + \\\n    2;\n\n  *out = wide;\n  return 0;\n}\n")
        entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))
        self.assertEqual(entry["line"], 12)

    def test_line_points_at_the_first_access(self):
        entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code("int APS5_VABI sceExampleLine(int* out)\n{\n  int a = 0;\n  *out = a;\n  return 0;\n}\n"))
        self.assertEqual(entry["line"], 4)


class HelperTests(unittest.TestCase):
    def helper_findings(self, source, other=""):
        text = guest_pointer_audit.source_code(source)
        definitions = [*guest_pointer_audit.helper_definitions(text, "Export.cpp"),
                       *guest_pointer_audit.helper_definitions(guest_pointer_audit.source_code(other), "Other.cpp")]
        return [(entry["function"], entry["parameter"], entry["kinds"], entry.get("helpers"))
                for entry in guest_pointer_audit.audit_text(text, guest_pointer_audit.Helpers(definitions), "Export.cpp")]

    def test_a_pointer_read_by_a_helper_is_reported_with_the_call_chain(self):
        source = (
            "namespace {\n"
            "std::size_t TextLength(const char* text) { return text ? std::strlen(text) : 0; }\n"
            "template <class T>\nint Wait(T* address, T expected, unsigned* timeout) { return *timeout == 0 ? 1 : 0; }\n"
            "int Push(int kind, const char* text) { return static_cast<int>(TextLength(text)); }\n"
            "}\n"
            "int APS5_VABI sceExampleMarker(const char* name) {\n    return Push(1, name ? name : \"\");\n}\n"
            "int APS5_VABI sceExampleWait(int* address, unsigned* timeout) { return Wait<int>(address, 1, timeout); }\n"
        )
        self.assertEqual(findings(source), [])
        self.assertEqual(self.helper_findings(source), [
            ("sceExampleMarker", "name", ["helper call"], ["Push > TextLength"]),
            ("sceExampleWait", "timeout", ["helper call"], ["Wait"]),
        ])

    def test_a_helper_that_copies_through_the_checked_helpers_is_not_reported(self):
        self.assertEqual(self.helper_findings(
            "bool Read(const void* source, void* target) { return GuestCopyIn_nid_no_patch(target, source, 4); }\n"
            "int APS5_VABI sceExampleRead(const int* in) { int local; return Read(in, &local) ? 0 : 1; }\n"), [])

    def test_only_the_pointer_itself_counts_as_passed(self):
        helper = "void Store(int* out, int value) { *out = value; }\n"
        for argument, reported in (("out", True), ("static_cast<int*>(out)", True), ("(int*)out", True), ("out + 1", True), ("ready ? out : &local", True),
                                   ("&local", False), ("out == nullptr ? &local : other", False), ("Lookup(out)", False), ("sizeof(out)", False)):
            with self.subTest(argument=argument):
                found = self.helper_findings(helper + f"int APS5_VABI sceExampleStore(void* out, bool ready) {{ int local; Store({argument}, 1); return 0; }}\n")
                self.assertEqual(found, [("sceExampleStore", "out", ["helper call"], ["Store"])] if reported else [])

    def test_a_direct_access_and_a_helper_call_are_one_finding(self):
        self.assertEqual(self.helper_findings(
            "void Store(int* out) { *out = 1; }\n"
            "int APS5_VABI sceExampleBoth(int* out) { out[1] = 0; Store(out); return 0; }\n"),
            [("sceExampleBoth", "out", ["helper call", "index"], ["Store"])])

    def test_recursive_helpers_end(self):
        self.assertEqual(self.helper_findings(
            "int First(int* p) { return Second(p); }\nint Second(int* p) { return First(p); }\n"
            "int APS5_VABI sceExampleLoop(int* p) { return First(p); }\n"), [])

    def test_a_helper_in_a_cycle_keeps_its_own_access(self):
        source = ("int First(int* p, int n) { return n ? Second(p, n) : *p; }\nint Second(int* p, int n) { return First(p, n - 1); }\n"
                  "int APS5_VABI sceExampleLoop(int* p) { return Second(p, 2); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleLoop", "p", ["helper call"], ["Second > First"])])

    def test_every_member_of_a_cycle_reports_the_access_behind_it(self):
        source = ("int First(int* p) { return Second(p) + Third(p); }\nint Second(int* p) { return First(p); }\nint Third(int* p) { return *p; }\n"
                  "int APS5_VABI sceExampleFirst(int* p) { return First(p); }\nint APS5_VABI sceExampleSecond(int* p) { return Second(p); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleFirst", "p", ["helper call"], ["First > Third"]),
                                                        ("sceExampleSecond", "p", ["helper call"], ["Second > First > Third"])])

    def test_overloads_are_chosen_by_argument_count(self):
        source = ("int Load(int* p, int offset) { return p[offset]; }\nint Load(int* p) { return p != nullptr; }\n"
                  "int APS5_VABI sceExampleOne(int* p) { return Load(p); }\nint APS5_VABI sceExampleTwo(int* p) { return Load(p, 1); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleTwo", "p", ["helper call"], ["Load"])])

    def test_comparisons_do_not_hide_a_helper_or_a_call(self):
        source = ("inline bool InRange(int base) { return base < 2 || base == 9; }\n"
                  "inline int Load(int* p) { return *p > (3 >> 1) ? 1 : 0; }\n"
                  "int APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n"
                  "int APS5_VABI sceExampleCompare(int* p, int limit) { return limit < Load(p) && limit > (3); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleLoad", "p", ["helper call"], ["Load"]),
                                                        ("sceExampleCompare", "p", ["helper call"], ["Load"])])

    def test_a_variadic_helper_takes_any_number_of_further_arguments(self):
        source = "void Sink(const int* p, ...) { Use(*p); }\n"
        for arguments in ("p", "p, 1", "p, 1, 2"):
            with self.subTest(arguments=arguments):
                self.assertEqual(self.helper_findings(source + f"void APS5_VABI sceExampleSink(const int* p) {{ Sink({arguments}); }}\n"),
                                 [("sceExampleSink", "p", ["helper call"], ["Sink"])])
        self.assertEqual(self.helper_findings(source + "void APS5_VABI sceExampleSink(const int* p) { int local = 0; Sink(&local, p); }\n"), [])

    def test_a_member_call_on_the_next_line_is_not_a_helper(self):
        self.assertEqual(self.helper_findings(
            "int Find(int* p) { return *p; }\n"
            "int APS5_VABI sceExampleFind(int* p) { return table.\n                    Find(p); }\n"), [])

    def test_template_commas_do_not_separate_arguments(self):
        source = "void Store(int* p, std::pair<int, int> value) { *p = value.first; }\n"
        for value in ("std::pair<int, int>{}", "std::pair<int, std::pair<int, int>>(value)", "Traits<int, 2>::Value"):
            with self.subTest(value=value):
                self.assertEqual(self.helper_findings(source + f"void APS5_VABI sceExampleStore(int* p) {{ Store(p, {value}); }}\n"),
                                 [("sceExampleStore", "p", ["helper call"], ["Store"])])
        self.assertEqual(self.helper_findings(
            "void Store(bool low, bool high, int* p) { *p = low + high; }\n"
            "void APS5_VABI sceExampleStore(int* p, int a, int b) { Store(a < b, b > a, p); }\n"),
            [("sceExampleStore", "p", ["helper call"], ["Store"])])

    def test_a_helper_call_in_a_checked_copy_is_followed_unless_only_its_address_is_taken(self):
        source = ("int Load(const int* p) { return *p; }\n"
                  "View& Checked(View* p) { if (!p) throw 1; return *p; }\n")
        self.assertEqual(self.helper_findings(source + "int APS5_VABI sceExampleWrite(int* out, const int* p) { return WriteGuest(out, Load(p)); }\n"),
                         [("sceExampleWrite", "p", ["helper call"], ["Load"])])
        self.assertEqual(self.helper_findings(source + "int Forward(int* out, const int* p) { return WriteGuest(out, Load(p)); }\n"
                                              "int APS5_VABI sceExampleForward(int* out, const int* p) { return Forward(out, p); }\n"),
                         [("sceExampleForward", "p", ["helper call"], ["Forward > Load"])])
        self.assertEqual(self.helper_findings(source + "int APS5_VABI sceExampleRead(View* p) { View view; return GuestCopyIn_nid_no_patch(&view, &Checked(p), sizeof(view)); }\n"), [])

    def test_a_conditional_counts_only_at_the_level_of_the_argument(self):
        source = "void Store(int* q) { *q = 1; }\n"
        for argument, reported in (("Lookup(ready ? p : nullptr)", False), ("static_cast<int*>(Lookup(ready ? p : nullptr))", False),
                                   ("ready ? p : nullptr", True), ("static_cast<int*>(ready ? nullptr : p)", True),
                                   ("(ready && Test(1)) ? p : nullptr", True), ("ready ? Lookup(ready ? 1 : 2) : p", True),
                                   ("ready ? Example::Null : p", True)):
            with self.subTest(argument=argument):
                self.assertEqual(self.helper_findings(source + f"void APS5_VABI sceExampleStore(int* p, bool ready) {{ Store({argument}); }}\n"),
                                 [("sceExampleStore", "p", ["helper call"], ["Store"])] if reported else [])

    def test_a_qualified_call_of_the_same_name_leaves_the_file(self):
        source = ("namespace {\nint Load(int& total, int* p) { return Example::Load(total, p); }\n}\n"
                  "int APS5_VABI sceExampleLoad(int* p) { int total = 0; return Load(total, p); }\n")
        self.assertEqual(self.helper_findings(source, "namespace Example {\nint Load(int& total, int* p) { return total + *p; }\n}\n"),
                         [("sceExampleLoad", "p", ["helper call"], ["Load > Load"])])

    def test_a_qualified_recursive_call_can_move_the_pointer_to_another_parameter(self):
        source = ("namespace Example {\nint Load(int* first, int* second, bool swap) { if (swap) return Example::Load(second, first, false); return *second; }\n}\n"
                  "int APS5_VABI sceExampleLoad(int* p) { int local = 0; return Example::Load(p, &local, true); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleLoad", "p", ["helper call"], ["Load > Load"])])

    def test_pointer_offsets_in_both_directions_count_as_passed(self):
        helper = "void Store(int* q) { *q = 1; }\n"
        for argument, reported in (("p - 1", True), ("p + -1", True), ("p--", True), ("p->next", False), ("p == nullptr", False)):
            with self.subTest(argument=argument):
                found = self.helper_findings(helper + f"int APS5_VABI sceExampleStore(int* p) {{ Store({argument}); return 0; }}\n")
                self.assertEqual([entry[3] for entry in found if entry[3]], [["Store"]] if reported else [])

    def test_a_member_call_after_any_amount_of_whitespace_is_not_followed(self):
        for gap in (20, 256, 5000):
            with self.subTest(gap=gap):
                self.assertEqual(self.helper_findings(
                    "int Find(int* p) { return *p; }\n"
                    f"int APS5_VABI sceExampleFind(int* p) {{ return table.\n{' ' * gap}Find(p); }}\n"), [])

    def test_default_arguments_of_a_prototype_apply_to_the_definition(self):
        prototype = "int Load(int* p, int n = 0);\n"
        definition = "int Load(int* p, int n) { return p[n]; }\n"
        export = "int APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n"
        found = [("sceExampleLoad", "p", ["helper call"], ["Load"])]
        self.assertEqual(self.helper_findings(definition + export), [])
        self.assertEqual(self.helper_findings(prototype + definition + export), found)
        self.assertEqual(self.helper_findings(prototype + export, definition), found)
        self.assertEqual(self.helper_findings(export, definition + prototype), [])
        self.assertEqual(self.helper_findings("int Load(int n, int* p = nullptr);\n" + definition + export), [])
        header = list(guest_pointer_audit.helper_definitions(prototype, "Load.hpp", header=True))
        helpers = guest_pointer_audit.Helpers([*header, *guest_pointer_audit.helper_definitions(definition, "Other.cpp")])
        self.assertEqual([entry["helpers"] for entry in guest_pointer_audit.audit_text(export, helpers, "Export.cpp")], [["Load"]])

    def test_default_arguments_of_a_variadic_prototype_apply_to_the_definition(self):
        source = ("int Load(int* p, int n = 0, ...);\nint Load(int* p, int n, ...) { return p[n]; }\n"
                  "int APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n")
        self.assertEqual(self.helper_findings(source), [("sceExampleLoad", "p", ["helper call"], ["Load"])])

    def test_a_call_is_not_read_as_a_prototype(self):
        helpers = "int Load(int* p, int n) { return p[n]; }\nint Load(int* p) { return p != nullptr; }\n"
        export = "int APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n"
        cast = "static_cast<int*>(q)"
        for statement in (f"return Load({cast}, n == 0);", f"return Load({cast}, n = 0);", f"if (n) return 0; else Load({cast}, n = 0);",
                          f"switch (n) {{ case 1: Load({cast}, n = 0); }}", f"return n && Load({cast}, n = 0);", f"return n * Load({cast}, n = 0);",
                          f"Example::Load({cast}, n = 0);", f"auto run = [&] {{ return Load({cast}, n = 0); }};",
                          f"struct Local {{ int value; }}; return Load({cast}, n = 0);"):
            for probe in (f"int Probe(void* q, int n) {{ {statement} return 0; }}\n",
                          f"struct Holder {{ int Probe(void* q, int n) const {{ {statement} return 0; }} }};\n",
                          f"namespace Other {{\nauto Probe(void* q, int n) ->  \n struct Result {{ {statement} return {{}}; }}\n}}\n"):
                with self.subTest(probe=probe):
                    self.assertEqual(self.helper_findings(probe + helpers + export), [])
        for initialiser in (f"int n = 0;\nconst int loaded = n && Load({cast}, n = 0);\n", f"template <class T> auto run = [] {{ return Load({cast}, n = 0); }};\n"):
            with self.subTest(initialiser=initialiser):
                self.assertEqual(self.helper_findings(initialiser + helpers + export), [])

    def test_prototypes_with_defaults_are_found_in_every_declaration_scope(self):
        source = "int Load(int* p, int n) { return p[n]; }\nint APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n"
        found = [("sceExampleLoad", "p", ["helper call"], ["Load"])]
        for prototype in ("int Load(int* p, int n = 0) noexcept;", "auto Load(int* p, int n = 0) -> int;", "[[nodiscard]] static int Load(int* p, int n = 0);",
                          "namespace Example {\nint Load(int* p, int n = 0);\n}", "extern \"C\" {\nint Load(int* p, int n = 0);\n}",
                          "#define EXAMPLE(value) (value)\nint Load(int* p, int n = 0);", "class [[nodiscard]] Example {\npublic:\n    static int Load(int* p, int n = 0);\n};",
                          "template <class T = int> struct Example { static int Load(int* p, int n = 0); };", "int First() { return 0; }\nint Load(int* p, int n = (1 == 2));",
                          "decltype(0)* Load(int* p, int n = 0);", "struct Example : Base<sizeof(int)> { static int Load(int* p, int n = 0); };",
                          "template <class... Ts> int Load(int* p, int n = sizeof...(Ts));"):
            with self.subTest(prototype=prototype):
                self.assertEqual(self.helper_findings(prototype + "\n" + source), found)

    def test_a_comparison_in_a_parameter_type_is_not_a_default_argument(self):
        source = "int Load(int* p, Array<1 == 2> other) { return p[0] + other.value; }\n"
        self.assertEqual(self.helper_findings(source + "int APS5_VABI sceExampleLoad(int* p) { return Load(p); }\n"), [])
        self.assertEqual(self.helper_findings(source + "int APS5_VABI sceExampleLoad(int* p) { return Load(p, {}); }\n"),
                         [("sceExampleLoad", "p", ["helper call"], ["Load"])])

    def test_rvalue_references_in_template_arguments_do_not_split_a_call(self):
        store = "void Store(int flag, int* p) { *p = flag; }\n"
        for argument, reported in (("Example<int&&, int>{}", True), ("Example<int, int&&>{}", True), ("Example<Args&&..., int>{}", True),
                                   ("a < b && c > (d)", True), ("a < b && c, d > (e)", False)):
            with self.subTest(argument=argument):
                source = store + f"int APS5_VABI sceExampleStore(int* p) {{ Store({argument}, p); return 0; }}\n"
                self.assertEqual(self.helper_findings(source), [("sceExampleStore", "p", ["helper call"], ["Store"])] if reported else [])

    def test_helpers_of_other_files_need_external_linkage(self):
        source = "int APS5_VABI sceExampleOther(int* p) { return Example::Load(p); }\n"
        self.assertEqual(self.helper_findings(source, "namespace Example {\nint Load(int* p) { return *p; }\n}\n"),
                         [("sceExampleOther", "p", ["helper call"], ["Load"])])
        self.assertEqual(self.helper_findings(source, "static int Load(int* p) { return *p; }\n"), [])

    def test_exports_and_member_calls_are_not_followed(self):
        self.assertEqual(self.helper_findings(
            "int Find(int* p) { return *p; }\nint APS5_VABI sceExampleRaw(int* p) { return *p; }\n"
            "int APS5_VABI sceExampleForward(int* p) { return sceExampleRaw(p) + table.Find(p); }\n"),
            [("sceExampleRaw", "p", ["dereference"], None)])


class SafeCopyWrapperTests(unittest.TestCase):
    def audit_files(self, files, follow_helpers=False):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, text in files.items():
                path = root / "core" / "libs" / "prx" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            with mock.patch.object(guest_pointer_audit, "ROOT", root), mock.patch.object(guest_pointer_audit, "PRX", root / "core" / "libs" / "prx"):
                return [(entry["function"], entry["parameter"], entry["kinds"])
                        for entry in guest_pointer_audit.audit([root / "core" / "libs" / "prx" / "libSceExample"], follow_helpers=follow_helpers)]

    def test_a_template_qualified_address_only_name_keeps_the_exemption_off(self):
        source = (
            "int APS5_VABI sceExampleMemberTemplate(Info* info) { Checker checker{}; return checker.template FreeTypeIsRegisteredBitmap_nid_no_patch<int>(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleMemberTemplatePlain(Info* info) { Checker checker{}; return checker.template FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleMemberTemplateArrow(Info* info) { Checker* checker = nullptr; return checker->template FreeTypeIsRegisteredBitmap_nid_no_patch<int>(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleTemplateCall(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch<int>(&info->bitmap) ? 0 : 1; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleMemberTemplate", "info", ["member"]),
            ("sceExampleMemberTemplatePlain", "info", ["member"]),
            ("sceExampleMemberTemplateArrow", "info", ["member"]),
            ("sceExampleTemplateCall", "info", ["member"]),
        ])

    def test_a_namespace_qualified_address_only_name_keeps_the_exemption_off(self):
        source = (
            "int APS5_VABI sceExampleQualified(Info* info) { return Other::FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleSpaceQualified(Info* info) { return Other ::FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleGlobal(Info* info) { return ::FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            "int APS5_VABI sceExampleNested(Info* info) { return Other::Inner::FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleQualified", "info", ["member"]),
            ("sceExampleSpaceQualified", "info", ["member"]),
            ("sceExampleNested", "info", ["member"]),
        ])

    def test_an_object_like_macro_named_like_an_address_only_callee_is_not_exempt(self):
        files = {
            "libSceExample/Export.cpp": (
                "#define FreeTypeIsRegisteredBitmap_nid_no_patch Reader\n"
                "int APS5_VABI sceExampleMacro(Info* info) { return FreeTypeIsRegisteredBitmap_nid_no_patch(&info->bitmap) ? 0 : 1; }\n"
            ),
        }
        self.assertEqual(self.audit_files(files), [("sceExampleMacro", "info", ["member"])])

    def test_safe_wrapper_addressed_field_and_index_are_not_reported(self):
        files = {
            "libSceExample/include/Copy.hpp": (
                "namespace Copy {\n"
                "template <typename T> bool CopyOutField(T* dst, const T& value) {\n"
                "  return GuestCopyOut_nid_no_patch(dst, &value, sizeof(T)); }\n"
                "template <typename T> bool CopyInField(const T* src, T& value) {\n"
                "  return GuestCopyIn_nid_no_patch(&value, src, sizeof(T)); }\n"
                "}\n"
            ),
            "libSceExample/Export.cpp": (
                "int APS5_VABI sceExampleSafe(Info* out, const Info* in, int* arr) {\n"
                "  int v = 0;\n"
                "  CopyOutField(&out->size, v);\n"
                "  CopyOutField(&out->nested.field, v);\n"
                "  CopyInField(&in->size, v);\n"
                "  CopyOutField(&arr[0], v);\n"
                "  return v;\n"
                "}\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [])
        self.assertEqual(self.audit_files(files, follow_helpers=True), [])

    def test_transitive_safe_wrapper_and_null_check_are_accepted(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "bool WriteBytes(void* dst, const void* src, std::size_t n) {\n"
                "  if (dst == nullptr) return false;\n"
                "  return GuestCopyOut_nid_no_patch(dst, src, n); }\n"
                "bool WritePair(void* a, void* b, const void* src, std::size_t n) {\n"
                "  return WriteBytes(a, src, n) && WriteBytes(b, src, n); }\n"
                "}\n"
                "int APS5_VABI sceExampleTransitive(Info* out) {\n"
                "  int v = 0;\n"
                "  return WritePair(&out->a, &out->b, &v, sizeof(v)) ? 0 : 14;\n"
                "}\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [])
        self.assertEqual(self.audit_files(files, follow_helpers=True), [])

    def test_direct_member_double_indirection_and_nested_index_remain_reported(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "bool CopyField(void* dst, const void* src, std::size_t n) {\n"
                "  return GuestCopyOut_nid_no_patch(dst, src, n); }\n"
                "bool CopyValue(void* dst, int value) {\n"
                "  return GuestCopyOut_nid_no_patch(dst, &value, sizeof(value)); }\n"
                "}\n"
                "int APS5_VABI sceExampleMember(Info* out) { return CopyValue(&out->a, out->b); }\n"
                "int APS5_VABI sceExampleDouble(Info* out) { int v = 0; return CopyField(&out->inner->x, &v, sizeof(v)); }\n"
                "int APS5_VABI sceExampleNestedIndex(int* arr) { int v = 0; return CopyField(&arr[arr[0]], &v, sizeof(v)); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleMember", "out", ["member"]),
            ("sceExampleDouble", "out", ["member"]),
            ("sceExampleNestedIndex", "arr", ["index"]),
        ])

    def test_unsafe_escaping_recursive_and_non_forwarding_wrappers_remain_reported(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "bool ReadsDirectly(int* p) { *p = 1; return GuestCopyOut_nid_no_patch(p, p, sizeof(*p)); }\n"
                "bool Escapes(int* p) { int* alias = p; *alias = 1; return GuestCopyOut_nid_no_patch(p, p, sizeof(*p)); }\n"
                "bool CallsUnknown(int* p) { Unknown(p); return GuestCopyOut_nid_no_patch(p, p, sizeof(*p)); }\n"
                "bool Recurses(int* p) { return Recurses(p); }\n"
                "}\n"
                "int APS5_VABI sceExampleDirect(Info* out) { return ReadsDirectly(&out->a); }\n"
                "int APS5_VABI sceExampleEscape(Info* out) { return Escapes(&out->a); }\n"
                "int APS5_VABI sceExampleUnknown(Info* out) { return CallsUnknown(&out->a); }\n"
                "int APS5_VABI sceExampleRecurse(Info* out) { return Recurses(&out->a); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleDirect", "out", ["member"]),
            ("sceExampleEscape", "out", ["member"]),
            ("sceExampleUnknown", "out", ["member"]),
            ("sceExampleRecurse", "out", ["member"]),
        ])

    def test_member_qualified_and_ambiguous_calls_are_not_treated_as_safe_wrappers(self):
        files = {
            "libSceExample/Safe.cpp": (
                "bool MaybeSafe(void* dst) { int v = 0; return GuestCopyOut_nid_no_patch(dst, &v, sizeof(v)); }\n"
            ),
            "libSceExample/Unsafe.cpp": (
                "bool MaybeSafe(int* dst) { *dst = 1; return true; }\n"
            ),
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "bool CopyField(void* dst) { int v = 0; return GuestCopyOut_nid_no_patch(dst, &v, sizeof(v)); }\n"
                "}\n"
                "int APS5_VABI sceExampleMemberCall(Info* out, Obj& obj) { return obj.CopyField(&out->a); }\n"
                "int APS5_VABI sceExampleQualifiedCall(Info* out) { return Other::CopyField(&out->a); }\n"
                "int APS5_VABI sceExampleAmbiguousCall(Info* out) { return MaybeSafe(&out->a); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleMemberCall", "out", ["member"]),
            ("sceExampleQualifiedCall", "out", ["member"]),
            ("sceExampleAmbiguousCall", "out", ["member"]),
        ])

    def test_internal_safe_wrapper_is_isolated_from_other_files_same_name(self):
        files = {
            "libSceExample/Other.cpp": (
                "namespace {\n"
                "bool ReadField(Cursor& c, int tag, Element& e) { return true; }\n"
                "}\n"
            ),
            "libSceExample/Ui.cpp": (
                "namespace {\n"
                "template <typename T> bool ReadField(const T* field, T& value) {\n"
                "  return GuestCopyIn_nid_no_patch(&value, field, sizeof(T)); }\n"
                "}\n"
                "int APS5_VABI sceExampleUi(Info* info) { int v = 0; return ReadField(&info->size, v) ? v : -1; }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [])

    def test_safe_wrapper_does_not_hide_other_direct_accesses_in_same_export(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "template <typename T> bool StoreGuest(void* dst, const T& v) {\n"
                "  return GuestCopyOut_nid_no_patch(dst, &v, sizeof(v)); }\n"
                "}\n"
                "int APS5_VABI sceExampleMixed(Info* self) {\n"
                "  int key = 1;\n"
                "  StoreGuest(&self->key, key);\n"
                "  self->value = 2;\n"
                "  return 0;\n"
                "}\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleMixed", "self", ["member"]),
        ])
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, text in files.items():
                path = root / "core" / "libs" / "prx" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text, encoding="utf-8")
            with mock.patch.object(guest_pointer_audit, "ROOT", root), mock.patch.object(guest_pointer_audit, "PRX", root / "core" / "libs" / "prx"):
                entry, = guest_pointer_audit.audit([root / "core" / "libs" / "prx" / "libSceExample"])
            self.assertEqual(entry["line"], 8)

    def test_pointer_returns_colon_ternary_and_postfix_forwarding_remain_reported(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "int* ReturnsPointer(int* p) { int v = 0; GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); return p; }\n"
                "bool TernaryUnknown(int* p, bool flag) { int v = 0; Unknown(flag ? nullptr:p); return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "bool IndexedForward(int** p) { int v = 0; return GuestCopyOut_nid_no_patch((p + 0)[0], &v, sizeof(v)); }\n"
                "bool PostfixForward(int** p) { int v = 0; return GuestCopyOut_nid_no_patch(p++[0], &v, sizeof(v)); }\n"
                "bool OffsetForward(int* p) { int v = 0; return GuestCopyOut_nid_no_patch((p + 0), &v, sizeof(v)); }\n"
                "}\n"
                "int APS5_VABI sceExampleReturn(Info* out) { return *ReturnsPointer(&out->a); }\n"
                "int APS5_VABI sceExampleColon(Info* out, bool flag) { return TernaryUnknown(&out->a, flag); }\n"
                "int APS5_VABI sceExampleIndexed(Info* out) { return IndexedForward(&out->ptr); }\n"
                "int APS5_VABI sceExamplePostfix(Info* out) { return PostfixForward(&out->ptr); }\n"
                "int APS5_VABI sceExampleOffset(Info* out) { return OffsetForward(&out->a); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleReturn", "out", ["member"]),
            ("sceExampleColon", "out", ["member"]),
            ("sceExampleIndexed", "out", ["member"]),
            ("sceExamplePostfix", "out", ["member"]),
        ])

    def test_macros_local_bindings_unmodeled_and_cross_file_overloads_block_suppression(self):
        files = {
            "libSceExample/Other.cpp": (
                "bool CrossCopy(int* p) { *p = 1; return true; }\n"
            ),
            "libSceExample/Export.cpp": (
                "bool MacroCopy(int* p) { int v = 0; return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "#define MacroCopy(ptr) (*(ptr) = 1)\n"
                "bool LocalCopy(int* p) { int v = 0; return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "bool TplCopy(void* p) { int v = 0; return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "template <class T> bool TplCopy(T p) { *p = 1; return true; }\n"
                "bool CrossCopy(void* p) { int v = 0; return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "bool Sink(int* p) { int v = 0; return GuestCopyOut_nid_no_patch(p, &v, sizeof(v)); }\n"
                "#define Sink(ptr) (*(ptr) = 1)\n"
                "bool UsesMacroSink(int* p) { return Sink(p); }\n"
                "bool UsesLocalSink(int* p) { auto Sink = [](int* q) { *q = 1; return true; }; return Sink(p); }\n"
                "int APS5_VABI sceExampleMacro(Info* out) { return MacroCopy(&out->a); }\n"
                "int APS5_VABI sceExampleLocal(Info* out) { auto LocalCopy = [](int* q) { *q = 1; return true; }; return LocalCopy(&out->a); }\n"
                "int APS5_VABI sceExampleTemplate(Info* out) { return TplCopy(&out->a); }\n"
                "int APS5_VABI sceExampleCross(Info* out) { return CrossCopy(&out->a); }\n"
                "int APS5_VABI sceExampleMacroSink(Info* out) { return UsesMacroSink(&out->a); }\n"
                "int APS5_VABI sceExampleLocalSink(Info* out) { return UsesLocalSink(&out->a); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [
            ("sceExampleMacro", "out", ["member"]),
            ("sceExampleLocal", "out", ["member"]),
            ("sceExampleTemplate", "out", ["member"]),
            ("sceExampleCross", "out", ["member"]),
            ("sceExampleMacroSink", "out", ["member"]),
            ("sceExampleLocalSink", "out", ["member"]),
        ])

    def test_nested_safe_wrapper_address_inside_safe_call_is_not_reported(self):
        files = {
            "libSceExample/Export.cpp": (
                "namespace {\n"
                "int ReadField(const int* p) { int v = 0; GuestCopyIn_nid_no_patch(&v, p, sizeof(v)); return v; }\n"
                "}\n"
                "int APS5_VABI sceExampleNested(int* out, const Info* in) { return WriteGuest(out, ReadField(&in->a)); }\n"
            ),
        }
        self.assertEqual(self.audit_files(files, follow_helpers=False), [])
        self.assertEqual(self.audit_files(files, follow_helpers=True), [])


class LinkageTests(unittest.TestCase):
    def test_anonymous_namespace_callback_is_not_reported(self):
        source = (
            "namespace {\n"
            "int APS5_VABI LibraryGetFaceScale(Metrics* out) { out->scale = 1; return 0; }\n"
            "}\n"
        )
        self.assertEqual(findings(source), [])

    def test_static_callback_is_not_reported(self):
        source = "static int APS5_VABI defaultAllocate(void* out, std::size_t size) { std::memset(out, 0, size); return 0; }\n"
        self.assertEqual(findings(source), [])

    def test_named_namespace_definition_is_reported(self):
        source = (
            "namespace detail {\n"
            "int APS5_VABI sceExampleGet(Info* info) { info->size = 1; return 0; }\n"
            "}\n"
        )
        self.assertEqual(findings(source), [("sceExampleGet", "info", ["member"])])

    def test_static_variable_in_a_previous_definition_does_not_hide_the_next_one(self):
        source = (
            "int APS5_VABI sceExampleFirst(int* out) { static int counter = 0; *out = counter; return 0; }\n"
            "int APS5_VABI sceExampleSecond(Info* info) { info->size = 2; return 0; }\n"
        )
        self.assertEqual(findings(source), [
            ("sceExampleFirst", "out", ["dereference"]),
            ("sceExampleSecond", "info", ["member"]),
        ])

    def test_exported_definition_outside_a_namespace_is_reported(self):
        source = "int APS5_VABI sceExamplePlain(std::uint32_t* out) { *out = 3; return 0; }\n"
        self.assertEqual(findings(source), [("sceExamplePlain", "out", ["dereference"])])


class CommandLineTests(unittest.TestCase):
    def run_main(self, argv, files, newline=None):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name, text in files.items():
                path = root / "core" / "libs" / "prx" / name
                path.parent.mkdir(parents=True, exist_ok=True)
                with path.open("w", encoding="utf-8", newline=newline) as stream:
                    stream.write(text)
            output = io.StringIO()
            with mock.patch.object(guest_pointer_audit, "ROOT", root), mock.patch.object(guest_pointer_audit, "PRX", root / "core" / "libs" / "prx"), contextlib.redirect_stdout(output):
                code = guest_pointer_audit.main(argv)
            return code, output.getvalue()

    def test_json_lists_findings_and_skips_tests(self):
        files = {
            "libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { *out = 1; return 0; }\n",
            "libSceExample/tests/Example.cpp": "int APS5_VABI sceExampleTest(int* out) { *out = 1; return 0; }\n",
        }
        code, output = self.run_main(["--json", "libSceExample"], files)
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(output), [{"library": "libSceExample", "file": "core/libs/prx/libSceExample/Export.cpp",
                                              "function": "sceExampleGet", "parameter": "out", "line": 1, "kinds": ["dereference"]}])

    def test_text_report_counts_per_library(self):
        code, output = self.run_main([], {"libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { out[0] = 1; return 0; }\n"})
        self.assertEqual(code, 0)
        self.assertIn("core/libs/prx/libSceExample/Export.cpp:1: sceExampleGet: parameter out (index)", output)
        self.assertIn("1 direct guest pointer accesses in 1 exported functions", output)

    def test_follow_helpers_reads_headers_and_names_the_helper(self):
        files = {
            "libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { return Store(out); }\n",
            "libSceExample/include/Store.hpp": "namespace {\ninline int Store(int* out) { *out = 1; return 0; }\n}\n",
        }
        code, output = self.run_main(["--require-zero", "libSceExample"], files)
        self.assertEqual(code, 0)
        self.assertNotIn("helper", output)
        code, output = self.run_main(["--require-zero", "--follow-helpers", "libSceExample"], files)
        self.assertEqual(code, 1)
        self.assertIn("core/libs/prx/libSceExample/Export.cpp:1: sceExampleGet: parameter out (helper call) through Store", output)
        self.assertIn("1 of them only through a helper function", output)
        _, output = self.run_main(["--json", "--follow-helpers", "libSceExample"], files)
        self.assertEqual(json.loads(output)[0]["helpers"], ["Store"])

    def test_require_zero_fails_on_findings(self):
        code, _ = self.run_main(["--require-zero", "libSceExample"], {"libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { *out = 1; return 0; }\n"})
        self.assertEqual(code, 1)

    def test_require_zero_passes_on_clean_library(self):
        code, _ = self.run_main(["--require-zero", "libSceExample"], {"libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { GuestCopyOut_nid_no_patch(out, &value, sizeof(value)); return 0; }\n"})
        self.assertEqual(code, 0)

    def test_require_zero_applies_to_json(self):
        code, output = self.run_main(["--json", "--require-zero", "libSceExample"], {"libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { *out = 1; return 0; }\n"})
        self.assertEqual(code, 1)
        self.assertEqual(json.loads(output)[0]["function"], "sceExampleGet")

    def test_crlf_line_spliced_definition_is_audited(self):
        files = {"libSceExample/Export.cpp":
                 "int APS5_\\\r\nVABI sceExampleCrlf(int* out) {\r\n  *out = 1;\r\n  return 0;\r\n}\r\n"}
        code, output = self.run_main(["--json", "libSceExample"], files, newline="")
        self.assertEqual(code, 0)
        self.assertEqual(json.loads(output), [{"library": "libSceExample", "file": "core/libs/prx/libSceExample/Export.cpp",
                                              "function": "sceExampleCrlf", "parameter": "out", "line": 3, "kinds": ["dereference"]}])

    def test_repeated_library_names_are_reported_once(self):
        files = {"libSceExample/Export.cpp": "int APS5_VABI sceExampleGet(int* out) { *out = 1; return 0; }\n"}
        code, output = self.run_main(["--json", "libSceExample", "libSceExample"], files)
        self.assertEqual(code, 0)
        self.assertEqual(len(json.loads(output)), 1)

    def test_unknown_library_is_a_usage_error(self):
        with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
            self.run_main(["libSceMissing"], {"libSceExample/Export.cpp": ""})
        self.assertEqual(raised.exception.code, 2)
        self.assertIn("not a library under core/libs/prx: libSceMissing", errors.getvalue())

    def test_library_selection_cannot_escape_prx(self):
        files = {
            "libSceExample/Export.cpp": "int APS5_VABI sceExample(int* out) { *out = 1; return 0; }\n",
            "../stray/Export.cpp": "int APS5_VABI sceOutside(int* out) { *out = 2; return 0; }\n",
        }
        for name in ("..", "../stray", "libSceExample/.."):
            with self.subTest(name=name):
                with contextlib.redirect_stderr(io.StringIO()) as errors, self.assertRaises(SystemExit) as raised:
                    self.run_main(["--json", name], files)
                self.assertEqual(raised.exception.code, 2)
                self.assertIn("not a library under core/libs/prx:", errors.getvalue())

    def test_broken_pipe_exits_cleanly_without_traceback(self):
        self.assert_closed_output(["libc"], 0)

    def test_broken_pipe_preserves_require_zero_verdict(self):
        self.assert_closed_output(["--require-zero", "libc"], 1)

    def assert_closed_output(self, arguments, status):
        import os
        import subprocess
        script = Path(guest_pointer_audit.__file__).resolve()
        read_fd, write_fd = os.pipe()
        os.close(read_fd)
        try:
            process = subprocess.Popen(
                [sys.executable, str(script), *arguments],
                stdout=write_fd,
                stderr=subprocess.PIPE,
            )
        finally:
            os.close(write_fd)
        try:
            _, stderr_bytes = process.communicate(timeout=15)
        except subprocess.TimeoutExpired:
            process.kill()
            _, stderr_bytes = process.communicate()
            raise
        stderr = stderr_bytes.decode("utf-8", errors="replace")
        self.assertEqual(process.returncode, status)
        self.assertEqual(stderr, "")


    def test_split_top_level_ignores_commas_inside_brackets(self):
        parts = guest_pointer_audit.split_top_level("a, f(b, c), [d, e]")
        self.assertEqual([text for _, text in parts], ["a", " f(b, c)", " [d, e]"])
        self.assertEqual(parts[0][0], 0)


    def test_split_top_level_angles_flag_controls_angle_nesting(self):
        text = "a<b, c>, d"
        with_angles = [part for _, part in guest_pointer_audit.split_top_level(text)]
        self.assertEqual(with_angles, ["a<b, c>", " d"])
        without = [part for _, part in guest_pointer_audit.split_top_level(text, angles=False)]
        self.assertEqual(without, ["a<b", " c>", " d"])
class ClosingTests(unittest.TestCase):
    def test_closing_matches_nested_parentheses(self):
        text = "f(a(b), c) x"
        self.assertEqual(guest_pointer_audit.closing(text, 1), 9)
        self.assertEqual(text[9], ")")
        self.assertEqual(guest_pointer_audit.closing("f(a", 1), len("f(a") - 1)


class NamesParameterTests(unittest.TestCase):
    def test_names_parameter_matches_whole_names_only(self):
        self.assertTrue(guest_pointer_audit.names_parameter("buf", "buf"))
        self.assertTrue(guest_pointer_audit.names_parameter("  buf ", "buf"))
        self.assertFalse(guest_pointer_audit.names_parameter("bufx", "buf"))

class PointerParameterTests(unittest.TestCase):
    def test_pointer_parameters_lists_pointer_names_only(self):
        self.assertEqual(guest_pointer_audit.pointer_parameters("int count, const char* text, uint32_t* out, int& ref"),
                         ["text", "out"])

    def test_pointer_parameters_accept_qualifiers_after_the_asterisk(self):
        self.assertEqual(guest_pointer_audit.pointer_parameters("int* __restrict p, char* __restrict__ q"), ["p", "q"])
        self.assertEqual(guest_pointer_audit.pointer_parameters("int* restrict a, int* volatile b, int* const __restrict c"),
                         ["a", "b", "c"])

    def test_pointer_parameters_ignores_defaults_and_function_pointers(self):
        self.assertEqual(guest_pointer_audit.pointer_parameters("int* fallback = nullptr, void (*callback)(int), int value"),
                         ["fallback"])



class SpliceTests(unittest.TestCase):
    def test_splice_lines_joins_continued_lines_and_keeps_line_count(self):
        self.assertEqual(guest_pointer_audit.splice_lines("a \\\nb\nc"), "a b\n\nc")

    def test_splice_lines_normalises_crlf(self):
        self.assertEqual(guest_pointer_audit.splice_lines("one\r\ntwo"), "one\ntwo")

    def test_splice_lines_keeps_a_trailing_backslash_line(self):
        self.assertEqual(guest_pointer_audit.splice_lines("a \\"), "a \n")



class SourceCodeTests(unittest.TestCase):
    def test_source_code_blanks_line_comments_and_keeps_code(self):
        text = "a = 1; // hi\n"
        blanked = guest_pointer_audit.source_code(text)
        self.assertEqual(blanked.rstrip("\n"), "a = 1;" + " " * 6)
        self.assertEqual(len(blanked), len(text))

    def test_source_code_replaces_string_literals(self):
        self.assertEqual(guest_pointer_audit.source_code('x = "ab";\n'), "x = LITERAL;\n")

    def test_source_code_blanks_a_single_line_block_comment(self):
        text = "a /* c */ b"
        blanked = guest_pointer_audit.source_code(text)
        self.assertEqual(blanked, "a" + " " * (len(text) - 2) + "b")
        self.assertNotIn("c", blanked)

    def test_source_code_blanks_a_line_comment_that_ends_the_file(self):
        text = "a = 1; // hi"
        blanked = guest_pointer_audit.source_code(text)
        self.assertTrue(blanked.startswith("a = 1;"))
        self.assertNotIn("hi", blanked)
        self.assertEqual(len(blanked), len(text))



class AccessKindTests(unittest.TestCase):
    def test_accesses_reports_each_kind_for_the_named_pointer(self):
        kinds = [kind for _, kind in guest_pointer_audit.accesses("p->x; *p = 1; p[2] = 0; q->y;", "p")]
        self.assertEqual(kinds, ["member", "dereference", "index"])

    def test_accesses_ignores_other_names(self):
        self.assertEqual(guest_pointer_audit.accesses("q->x; q[0] = 1;", "p"), [])

class QuietTests(unittest.TestCase):
    def test_quiet_blanks_the_operand_of_sizeof_keeping_the_width(self):
        text = "sizeof(p->x)"
        blanked = guest_pointer_audit.quiet(text)
        self.assertEqual(blanked, "sizeof(" + " " * 4 + ")")
        self.assertEqual(len(blanked), len(text))

    def test_quiet_blanks_only_the_listed_arguments_of_safe_copies(self):
        blanked = guest_pointer_audit.quiet("GuestCopyIn_nid_no_patch(dst, p->x, n)")
        self.assertNotIn("p->x", blanked)
        self.assertIn("n", blanked)
        self.assertEqual(guest_pointer_audit.quiet("GuestCopyIn_nid_no_patch(a, b)", safe=False), "GuestCopyIn_nid_no_patch(a, b)")

    def test_quiet_leaves_a_body_without_operands_untouched(self):
        self.assertEqual(guest_pointer_audit.quiet("p->x; q[0];"), "p->x; q[0];")


class CheckedDereferenceTests(unittest.TestCase):
    def test_checked_argument_dereferences_reports_a_dereference_in_a_safe_copy(self):
        found = guest_pointer_audit.checked_argument_dereferences("GuestCopyIn_nid_no_patch(*p, q, 1)", "p")
        self.assertEqual([kind for _, kind in found], ["dereference"])

    def test_checked_argument_dereferences_ignores_a_plain_pointer_argument(self):
        self.assertEqual(guest_pointer_audit.checked_argument_dereferences("GuestCopyIn_nid_no_patch(p, q, 1)", "p"), [])

    def test_internal_linkage_detects_static_and_anonymous_namespace_definitions(self):
        text = "static int a() {}\nint b() {}\nnamespace { int c() {} }\n"
        spans = guest_pointer_audit.anonymous_spans(text)
        self.assertEqual(len(spans), 1)
        self.assertTrue(guest_pointer_audit.internal_linkage(text, text.index("int a"), spans))
        self.assertFalse(guest_pointer_audit.internal_linkage(text, text.index("int b"), spans))
        self.assertTrue(guest_pointer_audit.internal_linkage(text, text.index("int c"), spans))


class SourceCodeBlankingTests(unittest.TestCase):
    def test_comments_become_spaces_and_literals_become_a_placeholder(self):
        text = 'int a; /* c1\nc2 */ const char *s = "x\\ny"; // tail\nint b;\n'
        code = guest_pointer_audit.source_code(text)
        self.assertEqual(code.count("\n"), text.count("\n"))
        self.assertIn("LITERAL", code)
        for gone in ("c1", "c2", "tail", "x\\ny"):
            self.assertNotIn(gone, code)
        for kept in ("int a;", "const char *s =", "int b;"):
            self.assertIn(kept, code)

    def test_multi_line_literal_keeps_its_line_count(self):
        text = 'f("a\\\nb");\ng();\n'
        code = guest_pointer_audit.source_code(text)
        self.assertEqual(code.count("\n"), text.count("\n"))
        self.assertIn("g();", code)

    def test_digit_separators_and_character_literals_do_not_hide_following_code(self):
        source = (
            "int APS5_VABI sceExampleQuotes(int* out) {\n"
            "  int n = 1'000 + 0x1F'FF;\n"
            "  int c = x'\\n';\n"
            '  const char* s = 9.L"/* not a comment";\n'
            "  *out = n + c;\n"
            "  return 0;\n"
            "}\n"
        )
        entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))
        self.assertEqual((entry["function"], entry["parameter"], entry["line"], entry["kinds"]),
                         ("sceExampleQuotes", "out", 5, ["dereference"]))

    def test_multiple_parameters_report_each_parameters_earliest_line(self):
        source = (
            "int APS5_VABI sceExampleMulti(Info* first, int* second) {\n"
            "  *second = 1;\n"
            "  first->size = 2;\n"
            "  return 0;\n"
            "}\n"
        )
        entries = guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))
        self.assertEqual([(e["parameter"], e["line"], e["kinds"]) for e in entries], [
            ("first", 3, ["member"]),
            ("second", 2, ["dereference"]),
        ])

    def test_line_spliced_vabi_definition_is_still_audited(self):
        source = "int APS5_\\\nVABI sceExampleSplit(int* out) {\n  *out = 1;\n  return 0;\n}\n"
        entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))
        self.assertEqual((entry["function"], entry["parameter"], entry["line"], entry["kinds"]),
                         ("sceExampleSplit", "out", 3, ["dereference"]))

    def test_trailing_return_and_noexcept_parentheses_do_not_hide_parameters(self):
        for source, expected_fn in (
            ("auto APS5_VABI sceExampleDecltype(int* q, int* out) -> decltype(0) {\n  *out = 1;\n  return 0;\n}\n",
             "sceExampleDecltype"),
            ("int APS5_VABI sceExampleNoexcept(int* out) noexcept(true) {\n  *out = 1;\n  return 0;\n}\n",
             "sceExampleNoexcept"),
        ):
            with self.subTest(expected_fn=expected_fn):
                entry, = guest_pointer_audit.audit_text(guest_pointer_audit.source_code(source))
                self.assertEqual((entry["function"], entry["parameter"], entry["line"], entry["kinds"]),
                                 (expected_fn, "out", 2, ["dereference"]))


if __name__ == "__main__":
    unittest.main()
