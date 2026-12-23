      INTEGER*1 FUNCTION GET_RCODE()
      GET_RCODE=10
      RETURN
      END
      SUBROUTINE SUBN()
      INTEGER*1 GET_RCODE
      INTEGER*4 IHOUR, IMIN, ISEC
      INTEGER*4 PNUM, TRADER, PIDX
      CHARACTER*12 CUSIP
      IHOUR = 9
      IMIN = 30
      ISEC = 5
      PNUM = 567
      TRADER = 42
      CUSIP = '123456AB7'
      PIDX = 7
      WRITE (8,20000,err=500) IHOUR, IMIN, ISEC, GET_RCODE(), PNUM,
     +      TRADER, CUSIP, PIDX
20000 FORMAT(3(i2.2,':'),'emsg:function: ','return from foo rcode ',i5,
     +      ' pnum/trader/cusip ',i5.5,1x,i5.5,a12,' pidx=',i5.5)
      RETURN
  500 PRINT *, 'WRITE to unit 8 failed'
      RETURN
      END
