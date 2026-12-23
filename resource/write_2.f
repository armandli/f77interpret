      INTEGER*1 FUNCTION GET_RCODE()
      GET_RCODE=10
      RETURN
      END
      SUBROUTINE SUBN()
      INTEGER*1 GET_RCODE
      INTEGER*4 PNUM
      CHARACTER*12 TRADER
      WRITE (8,20000,err=500)GET_RCODE(), PNUM, TRADER
20000 FORMAT(3(i2.2,':')'emsg:function: ','return from foo rcode ',i5,
     +      ' pnum/trader/cusip ',i5.5,1x,i5.5,a12,' pidx=',i5.5)
      RETURN
  500 PRINT *, 'WRITE to unit 8 failed'
      RETURN
      END
