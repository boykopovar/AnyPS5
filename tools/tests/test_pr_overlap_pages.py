import json
import sys
import threading
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import pr_overlap

URL = "repos/owner/project/pulls?state=open&base=main&sort=created&direction=asc&per_page=100"


def pull(number):
    return {"number": number, "user": {"login": f"author{number}"},
            "head": {"sha": f"sha{number}", "ref": f"branch{number}"}, "body": None}


def response(numbers, last=None, newline="\r\n"):
    headers = ["HTTP/2.0 200 OK", "Content-Type: application/json; charset=utf-8"]
    if last:
        headers.append(f'Link: <https://api.github.com/repositories/1/pulls?state=open&base=main&per_page=100&page=2>; rel="next", '
                       f'<https://api.github.com/repositories/1/pulls?state=open&base=main&per_page=100&page={last}>; rel="last"')
    return newline.join(headers) + newline + newline + json.dumps([pull(n) for n in numbers])


class ServedPages:
    def __init__(self, pages, last):
        self.pages = pages
        self.last = last
        self.requested = []
        self.lock = threading.Lock()

    def __call__(self, *args):
        self.assertion(args)
        number = int(args[2].rsplit("&page=", 1)[1])
        with self.lock:
            self.requested.append(number)
        return response(self.pages.get(number, []), self.last if number == 1 else None)

    @staticmethod
    def assertion(args):
        if args[:2] != ("api", "--include") or not args[2].startswith(URL + "&page="):
            raise AssertionError(f"unexpected gh call {args}")


class PaginationTests(unittest.TestCase):
    def open_prs(self, served):
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", side_effect=served), \
                patch.object(pr_overlap, "progress"):
            return pr_overlap.open_prs("main")

    def assertRequests(self, requested, *phases):
        self.assertEqual(len(requested), sum(map(len, phases)), requested)
        offset = 0
        for phase in phases:
            self.assertCountEqual(requested[offset:offset + len(phase)], phase, requested)
            offset += len(phase)

    def test_every_page_named_by_the_last_link_is_fetched(self):
        pages = {1: range(1, 101), 2: range(101, 201), 3: range(201, 251)}
        served = ServedPages(pages, last=3)
        found = self.open_prs(served)
        self.assertEqual(set(found), set(range(1, 251)))
        self.assertRequests(served.requested, [1], [3], [2, 1], [1, 2, 3])
        self.assertEqual(found[250], {"ref": "refs/pr/250", "sha": "sha250", "branch": "branch250", "author": "author250", "title": "", "depends": set(), "fixes": set()})

    def test_a_single_page_needs_one_request(self):
        served = ServedPages({1: range(1, 43)}, last=None)
        self.assertEqual(set(self.open_prs(served)), set(range(1, 43)))
        self.assertEqual(served.requested, [1])

    def test_null_authors_are_retained_without_inventing_an_identity(self):
        output = response([1, 2]).replace('"user": {"login": "author1"}', '"user": null')
        with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                patch.object(pr_overlap, "gh", return_value=output), patch.object(pr_overlap, "progress"):
            found = pr_overlap.open_prs("main")
        self.assertIsNone(found[1]["author"])
        self.assertEqual(found[2]["author"], "author2")

    def test_next_links_without_a_last_link_are_followed_even_on_short_pages(self):
        pages = {1: range(1, 3), 2: range(3, 5), 3: range(5, 6)}
        served = ServedPages(pages, last=None)

        def next_only(*args):
            result = served(*args)
            number = int(args[2].rsplit("&page=", 1)[1])
            if number < 3:
                link = f'Link: <https://api.github.com/repositories/1/pulls?page={number + 1}&per_page=100>; rel="next"'
                result = result.replace("\r\n\r\n", "\r\n" + link + "\r\n\r\n", 1)
            return result

        found = self.open_prs(next_only)
        self.assertEqual(set(found), set(range(1, 6)))
        self.assertRequests(served.requested, [1], [2], [3], [2, 1], [1, 2, 3])

    def test_next_only_full_final_page_checks_for_a_new_following_page(self):
        pages = {1: range(1, 101), 2: range(101, 201), 3: range(201, 202)}
        served = ServedPages(pages, last=None)

        def next_only(*args):
            result = served(*args)
            number = int(args[2].rsplit("&page=", 1)[1])
            if number == 1:
                link = 'Link: <https://api.github.com/repositories/1/pulls?page=2&per_page=100>; rel="next"'
                result = result.replace("\r\n\r\n", "\r\n" + link + "\r\n\r\n", 1)
            return result

        self.assertEqual(set(self.open_prs(next_only)), set(range(1, 202)))
        self.assertRequests(served.requested, [1], [2], [3], [2, 1], [1, 2, 3])

    def test_invalid_or_repeated_next_pages_are_rejected(self):
        for query in ("per_page=100", "page=one", "page=0", "page=1", "page=3", "page=2&page=3", "page=&page=2"):
            with self.subTest(query=query):
                link = f'Link: <https://api.github.com/repositories/1/pulls?{query}>; rel="next"'
                output = response(range(1, 3)).replace("\r\n\r\n", "\r\n" + link + "\r\n\r\n", 1)
                with patch.object(pr_overlap, "REPO", "owner/project", create=True), \
                        patch.object(pr_overlap, "gh", return_value=output):
                    with self.assertRaisesRegex(ValueError, "invalid next page link"):
                        pr_overlap.open_prs("main")

    def test_a_full_last_page_is_followed_by_the_next_one(self):
        pages = {1: range(1, 101), 2: range(101, 201), 3: range(201, 202)}
        served = ServedPages(pages, last=2)
        self.assertEqual(set(self.open_prs(served)), set(range(1, 202)))
        self.assertRequests(served.requested, [1], [2], [3], [2, 1], [1, 2, 3])

    def test_a_full_last_page_followed_by_an_empty_one_stops(self):
        served = ServedPages({1: range(1, 101), 2: range(101, 201)}, last=2)
        self.assertEqual(set(self.open_prs(served)), set(range(1, 201)))
        self.assertRequests(served.requested, [1], [2], [3], [1], [1, 2])

    def test_a_pull_request_shifted_onto_two_pages_retries_the_scan(self):
        served = ServedPages({1: range(1, 101), 2: range(101, 151)}, last=2)

        def duplicate_once(*args):
            result = served(*args)
            if served.requested == [1, 2]:
                return response(range(100, 150))
            return result

        self.assertEqual(set(self.open_prs(duplicate_once)), set(range(1, 151)))
        self.assertRequests(served.requested, [1], [2], [1], [1], [2], [1], [1, 2])

    def test_a_pull_request_shifted_off_a_page_read_too_early_retries_the_scan(self):
        before = {1: range(1, 101), 2: range(101, 201), 3: range(201, 251)}
        after = {1: [*range(1, 50), *range(51, 102)], 2: range(102, 202), 3: range(202, 251)}
        requested = []
        lock = threading.Lock()

        def closing(*args):
            ServedPages.assertion(args)
            number = int(args[2].rsplit("&page=", 1)[1])
            with lock:
                requested.append(number)
                early = number == 1 and requested.count(1) <= 2
            return response((before if early else after).get(number, []), 3 if number == 1 else None)

        found = self.open_prs(closing)
        self.assertEqual(set(found), set(range(1, 251)) - {50})
        self.assertRequests(requested, [1], [3], [2, 1], [1, 2, 3], [1], [3], [2, 1], [1, 2, 3])

    def test_the_remaining_pages_are_requested_at_once(self):
        pages = {1: range(1, 101), 2: range(101, 201), 3: range(201, 251)}
        served = ServedPages(pages, last=3)
        barriers = [threading.Barrier(2, timeout=10), threading.Barrier(3, timeout=10)]

        def concurrent(*args):
            result = served(*args)
            with served.lock:
                count = len(served.requested)
            if 3 <= count <= 4:
                barriers[0].wait()
            elif 5 <= count <= 7:
                barriers[1].wait()
            return result

        try:
            found = self.open_prs(concurrent)
        except threading.BrokenBarrierError:
            self.fail(f"pages were not requested at the same time: {served.requested}")
        self.assertEqual(set(found), set(range(1, 251)))
        self.assertRequests(served.requested, [1], [3], [2, 1], [1, 2, 3])

    def test_a_short_intermediate_page_fails_after_one_retry_without_duplicates(self):
        pages = {1: range(1, 101), 2: range(102, 201), 3: range(201, 251)}
        served = ServedPages(pages, last=3)
        with self.assertRaisesRegex(ValueError, "after one retry: unexpected length for pull request page 2"):
            self.open_prs(served)
        self.assertRequests(served.requested, [1], [3], [2, 1], [1], [3], [2, 1])

    def test_headers_with_plain_newlines_are_split_from_the_body(self):
        with patch.object(pr_overlap, "gh", return_value=response(range(1, 3), newline="\n")):
            head, body = pr_overlap.page(URL + "&page=1")
        self.assertTrue(head.startswith("HTTP/2.0 200 OK"))
        self.assertEqual(body, json.dumps([pull(1), pull(2)]))

    def test_a_non_array_page_is_rejected(self):
        with self.assertRaisesRegex(ValueError, "non-array page"):
            pr_overlap.json_pages('{"message": "Not Found"}')

    def test_a_malformed_unicode_escape_in_a_pull_request_body_is_read(self):
        page = r'[{"number": 14172, "body": "lowercase `\\\u00XX`, unpaired"}]'
        try:
            pages = pr_overlap.json_pages(page)
        except ValueError as error:
            self.fail(f"a page with a malformed escape was rejected: {error}")
        self.assertEqual([[pull["number"] for pull in found] for found in pages], [[14172]])

    def test_valid_escapes_are_decoded_unchanged(self):
        page = r'[{"title": "café \\ \"quoted\" \\u0041", "number": 1}]'
        pages = pr_overlap.json_pages(page)
        self.assertEqual(pages[0][0]["title"], 'café \\ "quoted" \\u0041')


if __name__ == "__main__":
    unittest.main()
