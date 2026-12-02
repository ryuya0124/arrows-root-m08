package com.ryuya.arrowsroot;

interface IUserService {
    void destroy() = 16777114;
    void exit() = 1;
    String start(String apkPath) = 2;
    String status() = 3;
    String info() = 4;
}
