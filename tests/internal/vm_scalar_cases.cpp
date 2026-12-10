#include "fixtures.hpp"
#include "test_hooks.hpp"
#include "test_support.hpp"
using namespace myb;

MYB_TEST(vm_scalar) {
    VmFixture f;
    auto r = f.run(
        "let x=3;{print(x);let x;x=7;print(x);}if(false){print(missing);}print(false&&missing);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "3\n7\nfalse\n");
    r = f.run("let x=1;{let x=x+1;}");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Uninitialized);
    r = f.run("print(x);let x=1;");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Name);
    r = f.run("let x;x=null;print(x);x=\"a\";print(x);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "null\na\n");
    r = f.run("print(true+missing);");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Name);
    r = f.run("print(1&&true);");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    r = f.run("let n=0;while(n<8){n=n+1;if(n==2){continue;}if(n==5){break;}print(n);}print(n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n3\n4\n5\n");
    r = f.run("let x=1;{x=2;let y=3;{let x=4;print(x);}}print(x);print(y);");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes == "4\n2\n" &&
            r.failure->reason == ReasonCode::Name);
    r = f.run(
        "print(true||missing);print(false||true);print(true&&false);while(false){print(missing);}");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "true\ntrue\nfalse\n");
    r = f.run("let n=0;while(n<3){let x;n=n+1;x=n;print(x);}");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n2\n3\n");
    r = f.run("print=write(\"R\");");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes == "R" && r.failure->reason == ReasonCode::Name);
}

MYB_TEST(vm_condition_paths) {
    VmFixture f;
    // if 的 && 两侧、while 与 do-while 条件都走比较跳转；真实路径顺序落入循环体。
    auto r = f.run("let a=1;let b=2;let c=3;let d=4;if(a<b&&c<d){print(1);}"
                   "while(a<b){a+=1;}do{c+=1;}while(c<d);print(a);print(c);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n2\n4\n");
    // 左侧为假时右侧不求值，短路副作用不出现。
    r = f.run("let calls=0;fn right(){calls+=1;return true;}"
              "if(false&&right()){print(1);}print(calls);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "0\n");
    // 非 Bool 操作数仍在 && 运算符位置报告 Type。
    r = f.run("if(1&&true){print(1);}");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    // 比较的操作数类型错误在比较运算符位置报告。
    r = f.run("let a=[];while(a<1){}");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    // 非比较条件仍由条件跳转严格检查 Bool。
    r = f.run("while(1){}");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    // 两个操作数都是已初始化局部时，槽位比较与通用路径给出同一结果。
    r = f.run("fn f(a,b){if(a<=b){return 1;}return 0;}"
              "print(f(1,2));print(f(2,1));print(f(2,2));");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n0\n1\n");
    r = f.run("fn f(a,b){if(a<b){return 1;}return 0;}print(f(1.5,2.5));print(f(2.5,1.5));");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n0\n");
    r = f.run("fn f(a,b){if(a<b){return 1;}return 0;}print(f(\"a\",\"b\"));print(f(\"b\",\"a\"));");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n0\n");
    r = f.run("fn f(a,b,c,d){if(a<b&&c<d){return 1;}return 0;}"
              "print(f(1,2,3,4));print(f(1,2,4,3));");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n0\n");
    r = f.run("fn f(n){let i=0;do{i+=1;}while(i<n);return i;}print(f(3));");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "3\n");
    // 槽位读取不会失败；比较本身仍按运算符位置报告类型错误。
    r = f.run("fn f(a,b){if(a<b){return 1;}return 0;}print(f(true,false));");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    // 未初始化局部不登记站点，错误分类保持 Uninitialized。
    r = f.run("fn f(){let a=1;let b;if(a<b){return 1;}return 0;}f();");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Uninitialized);
}

MYB_TEST(vm_growth_failure) {
    for (auto point : {FaultPoint::VmValues, FaultPoint::VmStates, FaultPoint::VmFrames}) {
        VmFixture f;
        TestHooks::fail_next(point);
        auto r = f.run("let x=1;print(x);");
        TestHooks::clear_fault();
        REQUIRE(r.exit_code == 3 && r.failure->domain == FailureDomain::Resource);
        REQUIRE(r.stdout_bytes.empty());
    }
}

MYB_TEST(vm_do_while) {
    VmFixture f;
    // 至少执行一次：条件首轮为假仍先执行循环体。
    auto r = f.run("let n=0;do{n=1;}while(false);print(n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n");
    // continue 跳到条件，条件重查后退出。
    r = f.run("let i=0;do{i+=1;if(i<3){continue;}print(i);}while(i<3);print(i);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "3\n3\n");
    // break 立即退出，不再求条件：条件中的未知名不得被读取。
    r = f.run("let n=0;do{n=1;break;}while(missing);print(n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n");
    // 循环体块作用域每轮重建，局部不泄漏到条件。
    r = f.run("let n=0;do{let inner=n;n+=1;}while(n<3);print(n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "3\n");
    // 条件在循环体作用域之外：体内 let 对条件不可见，运行到条件时报未声明名。
    r = f.run("do{let local=1;}while(local==1);");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes.empty() && r.failure->reason == ReasonCode::Name);
    // 条件类型错误在运行到条件时报告。
    r = f.run("do{print(1);}while(1);");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes == "1\n" && r.failure->reason == ReasonCode::Type);
    // return 从 do-while 直接返回函数。
    r = f.run("fn f(){let i=0;do{i+=1;if(i==2){return i;}}while(true);return 0;}print(f());");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "2\n");
    // 嵌套循环的 break/continue 只命中最近一层。
    r = f.run("let total=0;do{let j=0;do{j+=1;if(j==2){break;}total+=1;}while(j<5);"
              "total+=10;}while(total<10);print(total);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "11\n");
    // 加载阶段的语法错误不执行任何语句。
    for (auto source : {"do{}while(false)", "do print(1);while(false);", "do{}while"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.stdout_bytes.empty());
        REQUIRE(r.failure->domain == FailureDomain::Frontend);
        REQUIRE(r.failure->reason == ReasonCode::Syntax);
    }
    // check 模式只加载，不执行循环体。
    r = f.check("let n=0;do{write_text(\"created.txt\", \"x\");n+=1;}while(n<3);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes.empty());
}

MYB_TEST(vm_compound_assignment) {
    VmFixture f;
    auto r = f.run("let a=10;a+=5;print(a);a-=3;print(a);a*=2;print(a);a//=4;print(a);"
                   "a%=4;print(a);let d=7;d/=2;print(d);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "15\n12\n24\n6\n2\n3.5\n");
    // 只有 += 允许 String 拼接；其他运算和混合类型不做隐式转换。
    r = f.run("let s=\"a\";s+=\"b\";print(s);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "ab\n");
    for (auto source : {"let s=\"a\";s+=1;", "let s=\"a\";s-=1;", "let s=\"a\";s*=2;"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.stdout_bytes.empty() && r.failure->reason == ReasonCode::Type);
    }
    // 字段目标按声明类型检查：Float64 接受 Int64 提升，Int64 拒绝 /= 产生的 Float64。
    r = f.run("struct P{n:Int64;f:Float64;}let p=P{n:1,f:2.0};p.f+=1;print(p.f);p.n*=3;"
              "print(p.n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "3.0\n3\n");
    r = f.run("struct P{n:Int64;}let p=P{n:1};p.n/=2;");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    // C1：先读取目标旧值，再求右侧；下标求值的副作用不影响写入位置。
    r = f.run("fn f(){i=1;return 10;}let a=[1,2];let i=0;a[i]+=f();print(a[0]);print(a[1]);"
              "print(i);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "11\n2\n1\n");
    // 目标只求值一次。
    r = f.run("let calls=0;fn index(){calls+=1;return 0;}let a=[1];a[index()]+=10;print(calls);"
              "print(a[0]);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n11\n");
    // 读取目标先于右侧求值：未初始化目标先报错，右侧不产生输出。
    r = f.run("fn side(){print(\"rhs\");return 1;}let x;x+=side();");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes.empty() &&
            r.failure->reason == ReasonCode::Uninitialized);
    // 受保护名称在读取目标时报告，右侧不执行。
    r = f.run("print += write(\"R\");");
    REQUIRE(r.exit_code == 1 && r.stdout_bytes.empty() && r.failure->reason == ReasonCode::Name);
    r = f.run("missing += 1;");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Name);
    // 局部 +=1 / -=1 走融合指令；Float64 目标仍按 Int64 常量提升，结果保持 Float64。
    r = f.run("let i=1;i+=1;print(i);i-=1;print(i);let f=1.5;f+=1;print(f);f-=1;print(f);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "2\n1\n2.5\n1.5\n");
    // 非法目标与链式赋值在加载阶段拒绝。
    r = f.run("1 += 2;");
    REQUIRE(r.exit_code == 1 && r.failure->domain == FailureDomain::Structure &&
            r.failure->reason == ReasonCode::Syntax);
    r = f.run("let a=1;a+=1+=2;");
    REQUIRE(r.exit_code == 1 && r.failure->domain == FailureDomain::Frontend &&
            r.failure->reason == ReasonCode::Syntax);
    // 溢出、除零与 MIN // -1 与对应二元运算一致。
    for (auto source : {"let a=9223372036854775807;a+=1;", "let a=1;a//=0;",
                        "let a=-9223372036854775808;a//=-1;", "let a=1;a%=0;", "let a=1;a/=0;"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Arithmetic);
    }
}

MYB_TEST(vm_increment_expression) {
    VmFixture f;
    // 前缀返回新值，后缀返回旧值；表达式语句丢弃结果。
    auto r = f.run("let i=0;print(i++);print(i);print(++i);print(i--);print(i);print(--i);"
                   "i++;print(i);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "0\n1\n2\n2\n1\n0\n1\n");
    // 字段与元素目标。
    r = f.run("struct P{n:Int64;}let p=P{n:1};print(p.n++);print(p.n);print(++p.n);"
              "print(p.n);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n2\n3\n3\n");
    r = f.run("let a=[10];print(a[0]++);print(a[0]);print(--a[0]);print(a[0]);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "10\n11\n10\n10\n");
    // 可用于实参、赋值右侧、条件与下标。
    r = f.run("fn id(x){return x;}let i=0;print(id(i++));print(i);let j=0;"
              "print(j++<1);let a=[0,0];let k=0;a[k++]++;print(k);print(a[0]);print(a[1]);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "0\n1\ntrue\n1\n1\n0\n");
    // Float64 目标。
    r = f.run("let f=1.5;f++;print(f);--f;print(f);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "2.5\n1.5\n");
    // 目标只求值一次：字段接收者与下标各只求值一次。
    r = f.run("let calls=0;struct P{n:Int64;}fn get(){calls+=1;return P{n:0};}get().n++;"
              "print(calls);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "1\n");
    r = f.run("let calls=0;fn index(){calls+=1;return 0;}let a=[5];print(a[index()]++);"
              "print(calls);");
    REQUIRE(r.exit_code == 0 && r.stdout_bytes == "5\n1\n");
    // 溢出与类型错误。
    for (auto source : {"let i=9223372036854775807;i++;", "let i=-9223372036854775808;--i;"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Arithmetic);
    }
    for (auto source : {"let s=\"a\";s++;", "let b=true;b--;", "let z=null;++z;",
                        "let a=[1];a++;", "struct P{n:Int64;}let p=P{n:1};p++;"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Type);
    }
    // 未初始化与受保护名称在读取目标时报告。
    r = f.run("let x;x++;");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Uninitialized);
    r = f.run("print++;");
    REQUIRE(r.exit_code == 1 && r.failure->reason == ReasonCode::Name);
    // 非法目标在加载阶段拒绝：i++++、++i++ 与对自增结果赋值。
    for (auto source : {"let i=1;i++++;", "let i=1;++i++;", "let i=1;i++ = 1;"}) {
        r = f.run(source);
        REQUIRE(r.exit_code == 1 && r.failure->domain == FailureDomain::Structure &&
                r.failure->reason == ReasonCode::Syntax);
    }
}
