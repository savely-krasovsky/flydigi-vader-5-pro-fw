"""Use synthetic IR to check the SDK evidence readers."""

import unittest

from kernel import timer_capacity, timer_programming, zero_assertion


class KernelTests(unittest.TestCase):
    def test_storage(self):
        data = '''!1 = !DIGlobalVariable(name: "timer_pool", type: !2)
!2 = !DICompositeType(tag: DW_TAG_array_type, baseType: !3, size: 512)
!3 = !DICompositeType(name: "sys_timer", size: 256)'''
        self.assertEqual(timer_capacity(data), (2, 32))
        with self.assertRaises(ValueError):
            timer_capacity(data.replace("512", "513"))

    def test_guard(self):
        data = """define i8* @pvPortMalloc(i32 %size) {
  %empty = icmp eq i32 %size, 0
  br i1 %empty, label %error, label %start
error:
  call void @vAssertCalled()
  unreachable
start:
  ret i8* null
}"""
        self.assertTrue(zero_assertion(data))
        self.assertFalse(zero_assertion(data.replace("eq", "ne")))
        self.assertFalse(zero_assertion(data.replace("label %error", "label %start")))

    def test_call_site(self):
        body = "define void @__usr_timer_add() {\n  call void @timer1_run()\n}"
        self.assertEqual(timer_programming(body), "yes")
        self.assertEqual(timer_programming(body.replace("call void @timer1_run()", "ret void") +
                                           "\ndeclare void @timer1_run()"), "no")
