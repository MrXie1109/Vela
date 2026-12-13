/* end confdefs.h.  */


          #ifdef _WIN32
          #ifndef WIN32_LEAN_AND_MEAN
          #define WIN32_LEAN_AND_MEAN
          #endif
          #include <winsock2.h>
          #endif

int main(void)
{

          gethostbyname("localhost");

 ;
 return 0;
}

